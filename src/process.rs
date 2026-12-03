use crate::models::{Cancel, monotonic_seconds};
use nix::sys::signal::{Signal, killpg};
use nix::unistd::{AccessFlags, Pid, access};
use std::io::Read;
use std::os::unix::process::{CommandExt, ExitStatusExt};
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::mpsc::{self, Sender};
use std::thread;
use std::time::Duration;

const OUTPUT_LIMIT: usize = 8 * 1024 * 1024 + 4096;
const ERROR_LIMIT: usize = 64 * 1024;

#[derive(Clone, Debug, PartialEq)]
pub struct ProcessResult {
    pub exit_code: i32,
    pub output: Vec<u8>,
    pub error: Vec<u8>,
    pub timed_out: bool,
    pub cancelled: bool,
}

impl Default for ProcessResult {
    fn default() -> Self {
        Self {
            exit_code: -1,
            output: Vec::new(),
            error: Vec::new(),
            timed_out: false,
            cancelled: false,
        }
    }
}

impl ProcessResult {
    fn failed(message: impl Into<String>) -> Self {
        Self {
            exit_code: -1,
            error: message.into().into_bytes(),
            ..Self::default()
        }
    }
}

#[derive(Clone, Copy)]
enum Stream {
    Output,
    Error,
}

struct ReadOutcome {
    stream: Stream,
    bytes: Vec<u8>,
    limited: bool,
}

fn read_bounded(mut reader: impl Read, limit: usize, stream: Stream, sender: Sender<ReadOutcome>) {
    let mut bytes = Vec::new();
    let mut limited = false;
    let mut buffer = [0_u8; 8192];
    loop {
        match reader.read(&mut buffer) {
            Ok(0) => break,
            Ok(count) => {
                if bytes.len() + count > limit {
                    limited = true;
                    break;
                }
                bytes.extend_from_slice(&buffer[..count]);
            }
            Err(error) if error.kind() == std::io::ErrorKind::Interrupted => continue,
            Err(_) => break,
        }
    }
    let _ = sender.send(ReadOutcome {
        stream,
        bytes,
        limited,
    });
}

fn executable_file(path: &Path) -> bool {
    path.metadata().is_ok_and(|metadata| metadata.is_file())
        && access(path, AccessFlags::X_OK).is_ok()
}

pub fn command_exists(name: &str) -> bool {
    if name.is_empty() {
        return false;
    }
    let path = Path::new(name);
    if name.contains('/') {
        return executable_file(path);
    }
    let search = std::env::var_os("PATH")
        .map(PathBuf::from)
        .unwrap_or_else(|| PathBuf::from("/bin:/usr/bin"));
    for directory in std::env::split_paths(&search) {
        let directory = if directory.as_os_str().is_empty() {
            Path::new(".")
        } else {
            directory.as_path()
        };
        if executable_file(&directory.join(name)) {
            return true;
        }
    }
    false
}

/// Runs a command directly, without a shell, while enforcing cancellation,
/// timeout, descendant cleanup, and independent stdout/stderr size limits.
pub fn run_process(args: &[String], timeout: f64, cancel: Option<&Cancel>) -> ProcessResult {
    if args.is_empty() || args[0].is_empty() {
        return ProcessResult::failed("No subprocess command supplied.");
    }
    if args.iter().any(|argument| argument.as_bytes().contains(&0)) {
        return ProcessResult::failed("A subprocess argument contains a null byte.");
    }
    if cancel.is_some_and(|flag| flag.load(std::sync::atomic::Ordering::Relaxed)) {
        return ProcessResult {
            exit_code: -1,
            cancelled: true,
            ..ProcessResult::default()
        };
    }
    if !timeout.is_finite() || timeout <= 0.0 {
        return ProcessResult {
            exit_code: -1,
            timed_out: true,
            ..ProcessResult::default()
        };
    }

    let mut child = match Command::new(&args[0])
        .args(&args[1..])
        .stdin(Stdio::null())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .process_group(0)
        .spawn()
    {
        Ok(child) => child,
        Err(error) => return ProcessResult::failed(format!("{}: {error}", args[0])),
    };

    let (sender, receiver) = mpsc::channel();
    thread::spawn({
        let sender = sender.clone();
        let stdout = child.stdout.take().expect("piped stdout");
        move || read_bounded(stdout, OUTPUT_LIMIT, Stream::Output, sender)
    });
    thread::spawn({
        let sender = sender.clone();
        let stderr = child.stderr.take().expect("piped stderr");
        move || read_bounded(stderr, ERROR_LIMIT, Stream::Error, sender)
    });

    let deadline = monotonic_seconds() + timeout;
    let mut result = ProcessResult::default();
    let mut status = None;
    let mut output = None;
    let mut error = None;
    let mut killed = false;

    loop {
        while let Ok(outcome) = receiver.try_recv() {
            match outcome.stream {
                Stream::Output => output = Some(outcome),
                Stream::Error => error = Some(outcome),
            }
        }
        let output_limited = output.as_ref().is_some_and(|item| item.limited)
            || error.as_ref().is_some_and(|item| item.limited);
        let cancelled = cancel.is_some_and(|flag| flag.load(std::sync::atomic::Ordering::Relaxed));
        let timed_out = monotonic_seconds() >= deadline;

        if !killed && (cancelled || timed_out || output_limited) {
            result.cancelled = cancelled;
            result.timed_out = !cancelled && !output_limited;
            kill_process_group(&mut child);
            killed = true;
        }

        if status.is_none() {
            match child.try_wait() {
                Ok(exit) => status = exit,
                Err(_) => break,
            }
        }
        if killed {
            if status.is_none() {
                status = child.wait().ok();
            }
            // The whole process group has been killed, so pipe writers cannot
            // leave reader threads blocked after the direct child exits.
            while output.is_none() || error.is_none() {
                match receiver.recv() {
                    Ok(outcome) => match outcome.stream {
                        Stream::Output => output = Some(outcome),
                        Stream::Error => error = Some(outcome),
                    },
                    Err(_) => break,
                }
            }
            break;
        }
        if status.is_some() && output.is_some() && error.is_some() {
            break;
        }
        thread::sleep(Duration::from_millis(5));
    }

    let output_limited = output.as_ref().is_some_and(|item| item.limited)
        || error.as_ref().is_some_and(|item| item.limited);
    if let Some(outcome) = output {
        result.output = outcome.bytes;
    }
    if let Some(outcome) = error {
        result.error = outcome.bytes;
    }
    if output_limited {
        result.error = b"Subprocess output exceeded its size limit.".to_vec();
    }
    if result.cancelled || result.timed_out || output_limited {
        result.exit_code = -1;
        return result;
    }
    result.exit_code = status.map_or(-1, |status| {
        status
            .code()
            .unwrap_or_else(|| 128 + status.signal().unwrap_or(0))
    });
    result
}

fn kill_process_group(child: &mut std::process::Child) {
    let pid = Pid::from_raw(child.id() as i32);
    if killpg(pid, Signal::SIGKILL).is_err() {
        let _ = child.kill();
    }
}
