use std::env;
use std::ffi::OsString;
use std::fs;
use std::io;
use std::os::fd::{AsFd, AsRawFd, OwnedFd};
use std::os::unix::fs::{OpenOptionsExt, PermissionsExt};
use std::path::PathBuf;
use std::process::{Child, Command, ExitStatus, Stdio};
use std::time::{Duration, Instant};

use nix::errno::Errno;
use nix::libc;
use nix::poll::{PollFd, PollFlags, poll};
use nix::sys::signal::{Signal, kill};
use nix::sys::termios::{
    InputFlags, LocalFlags, OutputFlags, SetArg, SpecialCharacterIndices, Termios, cfgetispeed,
    cfgetospeed, tcgetattr, tcsetattr,
};
use nix::unistd::{Pid, read, write};
use tempfile::TempDir;

type TestResult = Result<(), Box<dyn std::error::Error>>;

fn require(condition: bool, message: impl Into<String>) -> TestResult {
    if condition {
        Ok(())
    } else {
        Err(io::Error::other(message.into()).into())
    }
}

fn contains_bytes(haystack: &[u8], needle: &[u8], after: usize) -> bool {
    let Some(remaining) = haystack.get(after..) else {
        return false;
    };
    if needle.is_empty() {
        return true;
    }
    remaining
        .windows(needle.len())
        .any(|window| window == needle)
}

struct Fixture {
    directory: TempDir,
    command_log: PathBuf,
}

impl Fixture {
    fn new() -> Result<Self, Box<dyn std::error::Error>> {
        let directory = tempfile::Builder::new()
            .prefix("terminal-lyrics-pty-")
            .tempdir()?;
        let command_log = directory.path().join("commands");
        let fixture = Self {
            directory,
            command_log,
        };

        fixture.script(
            "playerctl",
            r#"#!/bin/sh
if [ "${1-}" = '--player' ]; then
  [ "${2-}" = 'fixture' ] || exit 9
  shift 2
fi
if [ "${TL_TEST_NO_PLAYER-}" = 1 ]; then exit 1; fi
case "${1-}" in
  metadata)
    [ "${2-}" = '--format' ] || exit 8
    position=1500000; duration=120000000; status=Playing
    if [ "${TL_TEST_EXTREME-}" = 1 ]; then position=1e308; duration=1e308; fi
    if [ "${TL_TEST_PAUSED-}" = 1 ]; then status=Paused; fi
    printf '%s\037%s\037%s\037%s\037%s\037%s\037%s\037%s\n' 'Fixture Song' 'Fixture Artist' 'Fixture Album' 'fixture' "$status" "$position" "$duration" '/fixture/track'
    ;;
  play-pause|next|previous) printf '%s\n' "$1" >> "$TL_TEST_COMMAND_LOG" ;;
  *) exit 7 ;;
esac
"#,
        )?;

        let synced = (0..40)
            .map(|line| format!("[00:{line:02}.00]Fixture lyric {line:02}"))
            .collect::<Vec<_>>()
            .join("\\n");
        let record = concat!(
            "[{\"id\":1,\"trackName\":\"Fixture Song\",",
            "\"artistName\":\"Fixture Artist\",\"albumName\":\"Fixture Album\","
        );
        let lyrics = format!("\"syncedLyrics\":\"{synced}\"}}]");
        let json = format!("{record}\"duration\":120,{lyrics}");
        let unknown_duration_json = format!("{record}{lyrics}");
        fixture.script(
            "curl",
            &format!(
                r#"#!/bin/sh
if [ "${{TL_TEST_EXTREME-}}" = 1 ]; then
  printf '%s\n200' '{unknown_duration_json}'
else
  printf '%s\n200' '{json}'
fi
"#
            ),
        )?;

        Ok(fixture)
    }

    fn script(&self, name: &str, text: &str) -> TestResult {
        let path = self.directory.path().join(name);
        fs::write(&path, text)?;
        fs::set_permissions(&path, fs::Permissions::from_mode(0o700))?;
        Ok(())
    }
}

struct Session {
    master: OwnedFd,
    slave: OwnedFd,
    child: Child,
    original: Termios,
    status: Option<ExitStatus>,
    output: Vec<u8>,
}

impl Session {
    fn new(
        fixture: &Fixture,
        monochrome: bool,
        extreme: bool,
        paused: bool,
        no_player: bool,
    ) -> Result<Self, Box<dyn std::error::Error>> {
        let master: OwnedFd = fs::OpenOptions::new()
            .read(true)
            .write(true)
            .custom_flags(libc::O_NOCTTY | libc::O_CLOEXEC | libc::O_NONBLOCK)
            .open("/dev/ptmx")?
            .into();
        let slave_path = Self::initialize_master(&master)?;
        let slave: OwnedFd = fs::OpenOptions::new()
            .read(true)
            .write(true)
            .custom_flags(libc::O_NOCTTY | libc::O_CLOEXEC)
            .open(slave_path)?
            .into();

        let mut original = tcgetattr(&slave)?;
        original.input_flags |= InputFlags::ICRNL;
        original.output_flags |= OutputFlags::OPOST;
        original.local_flags |= LocalFlags::ECHO | LocalFlags::ICANON | LocalFlags::ISIG;
        original.control_chars[SpecialCharacterIndices::VINTR as usize] = 3;
        original.control_chars[SpecialCharacterIndices::VMIN as usize] = 1;
        original.control_chars[SpecialCharacterIndices::VTIME as usize] = 0;
        tcsetattr(&slave, SetArg::TCSANOW, &original)?;
        Self::set_window_size(&master, 24, 120)?;

        let inherited_path = env::var_os("PATH").unwrap_or_else(|| OsString::from("/usr/bin:/bin"));
        let child_path = env::join_paths(
            std::iter::once(fixture.directory.path().to_path_buf())
                .chain(env::split_paths(&inherited_path)),
        )?;

        let refresh = if extreme { "1e308" } else { "0.1" };
        let offset = if extreme { "1e308" } else { "0" };
        let mut command = Command::new(env!("CARGO_BIN_EXE_terminal-lyrics"));
        command
            .args([
                "--player",
                "fixture",
                "--refresh",
                refresh,
                "--offset",
                offset,
            ])
            .stdin(Stdio::from(slave.try_clone()?))
            .stdout(Stdio::from(slave.try_clone()?))
            .stderr(Stdio::from(slave.try_clone()?))
            .env("PATH", child_path)
            .env("TERM", "xterm-256color")
            .env("LC_ALL", "C.UTF-8")
            .env("TL_TEST_COMMAND_LOG", &fixture.command_log);
        Self::set_flag_environment(&mut command, "TL_TEST_EXTREME", extreme);
        Self::set_flag_environment(&mut command, "TL_TEST_PAUSED", paused);
        Self::set_flag_environment(&mut command, "TL_TEST_NO_PLAYER", no_player);
        Self::set_flag_environment(&mut command, "NO_COLOR", monochrome);
        let child = command.spawn()?;

        Ok(Self {
            master,
            slave,
            child,
            original,
            status: None,
            output: Vec::new(),
        })
    }

    fn set_flag_environment(command: &mut Command, name: &str, enabled: bool) {
        if enabled {
            command.env(name, "1");
        } else {
            command.env_remove(name);
        }
    }

    fn initialize_master(master: &OwnedFd) -> io::Result<PathBuf> {
        let unlock: libc::c_int = 0;
        // SAFETY: `master` is a live Linux PTY master and TIOCSPTLCK expects a
        // valid pointer to a C int. No other references to `unlock` exist.
        let result = unsafe { libc::ioctl(master.as_raw_fd(), libc::TIOCSPTLCK, &unlock) };
        if result == -1 {
            return Err(io::Error::last_os_error());
        }

        let mut number: libc::c_int = 0;
        // SAFETY: `master` is still live and TIOCGPTN writes one C int to the
        // valid, exclusively borrowed `number` output location.
        let result = unsafe { libc::ioctl(master.as_raw_fd(), libc::TIOCGPTN, &mut number) };
        if result == -1 {
            return Err(io::Error::last_os_error());
        }
        Ok(PathBuf::from(format!("/dev/pts/{number}")))
    }

    fn set_window_size(master: &OwnedFd, rows: u16, columns: u16) -> TestResult {
        let dimensions = libc::winsize {
            ws_row: rows,
            ws_col: columns,
            ws_xpixel: 0,
            ws_ypixel: 0,
        };
        // SAFETY: `master` is a live PTY master and TIOCSWINSZ only reads the
        // initialized winsize value for the duration of this call.
        let result = unsafe { libc::ioctl(master.as_raw_fd(), libc::TIOCSWINSZ, &dimensions) };
        require(
            result == 0,
            format!(
                "Cannot resize pseudo-terminal: {}",
                io::Error::last_os_error()
            ),
        )
    }

    fn send(&mut self, keys: &str) -> TestResult {
        let bytes = keys.as_bytes();
        let mut written = 0;
        let deadline = Instant::now() + Duration::from_secs(2);
        while written < bytes.len() {
            match write(&self.master, &bytes[written..]) {
                Ok(0) => return Err(io::Error::other("Cannot write terminal keys").into()),
                Ok(count) => written += count,
                Err(Errno::EAGAIN) | Err(Errno::EINTR) => {
                    require(Instant::now() < deadline, "Timed out writing terminal keys")?;
                    self.pump()?;
                }
                Err(error) => {
                    return Err(
                        io::Error::other(format!("Cannot write terminal keys: {error}")).into(),
                    );
                }
            }
        }
        Ok(())
    }

    fn expect(&mut self, text: &str, after: usize) -> TestResult {
        let deadline = Instant::now() + Duration::from_secs(3);
        while !contains_bytes(&self.output, text.as_bytes(), after) {
            require(
                Instant::now() < deadline,
                format!("Timed out waiting for terminal text: {text}"),
            )?;
            self.pump()?;
            require(
                self.status.is_none(),
                format!("Terminal app exited before displaying: {text}"),
            )?;
        }
        Ok(())
    }

    fn key_expect(&mut self, keys: &str, text: &str) -> TestResult {
        let after = self.output.len();
        self.send(keys)?;
        self.expect(text, after)
    }

    fn expect_quiet(&mut self, duration: Duration) -> TestResult {
        let before = self.output.len();
        let deadline = Instant::now() + duration;
        while Instant::now() < deadline {
            self.pump()?;
        }
        require(
            self.output.len() == before,
            "Unchanged paused playback caused redundant terminal redraws",
        )
    }

    fn resize(&mut self, rows: u16, columns: u16) -> TestResult {
        Self::set_window_size(&self.master, rows, columns)?;
        // Command is deliberately used without an unsafe pre_exec controlling-
        // terminal setup, so the kernel cannot deliver this PTY change for us.
        self.signal(Signal::SIGWINCH)
    }

    fn signal(&self, signal: Signal) -> TestResult {
        kill(Pid::from_raw(self.child.id() as i32), signal)?;
        Ok(())
    }

    fn wait_exit(&mut self, expected: i32) -> TestResult {
        let deadline = Instant::now() + Duration::from_secs(3);
        while self.status.is_none() {
            require(
                Instant::now() < deadline,
                "Terminal app did not quit promptly",
            )?;
            self.pump()?;
        }
        self.pump()?;
        let status = self.status.expect("exit status checked above");
        require(
            status.code() == Some(expected),
            format!("Unexpected terminal app exit status: {status}"),
        )?;
        require(
            contains_bytes(&self.output, b"\x1b[?1049h", 0)
                && contains_bytes(&self.output, b"\x1b[?25l", 0),
            "App did not enter terminal display mode",
        )?;
        require(
            contains_bytes(&self.output, b"\x1b[?25h", 0)
                && contains_bytes(&self.output, b"\x1b[?1049l", 0),
            "App did not restore cursor/alternate screen",
        )?;

        let restored = tcgetattr(&self.slave)?;
        require(
            restored.input_flags == self.original.input_flags
                && restored.output_flags == self.original.output_flags
                && restored.control_flags == self.original.control_flags
                && restored.local_flags == self.original.local_flags
                && restored.control_chars == self.original.control_chars
                && cfgetispeed(&restored) == cfgetispeed(&self.original)
                && cfgetospeed(&restored) == cfgetospeed(&self.original),
            "Terminal input settings were not restored",
        )
    }

    fn require_raw(&self) -> TestResult {
        let current = tcgetattr(&self.slave)?;
        require(
            !current
                .local_flags
                .intersects(LocalFlags::ICANON | LocalFlags::ECHO)
                && !current.output_flags.contains(OutputFlags::OPOST),
            "App did not enable immediate unechoed input",
        )
    }

    fn expect_commands(&mut self, fixture: &Fixture) -> TestResult {
        let deadline = Instant::now() + Duration::from_secs(3);
        loop {
            let commands = match fs::read(&fixture.command_log) {
                Ok(commands) => commands,
                Err(error) if error.kind() == io::ErrorKind::NotFound => Vec::new(),
                Err(error) => return Err(error.into()),
            };
            if contains_bytes(&commands, b"play-pause\nnext\nprevious\n", 0) {
                return Ok(());
            }
            require(
                Instant::now() < deadline,
                "Playback shortcuts did not reach playerctl",
            )?;
            self.pump()?;
        }
    }

    fn pump(&mut self) -> TestResult {
        let mut descriptors = [PollFd::new(self.master.as_fd(), PollFlags::POLLIN)];
        match poll(&mut descriptors, 20u16) {
            Ok(_) | Err(Errno::EINTR) => {}
            Err(error) => {
                return Err(
                    io::Error::other(format!("Cannot poll terminal output: {error}")).into(),
                );
            }
        }

        loop {
            let mut buffer = [0u8; 16_384];
            match read(&self.master, &mut buffer) {
                Ok(0) => break,
                Ok(count) => {
                    self.output.extend_from_slice(&buffer[..count]);
                    require(
                        self.output.len() <= 4 * 1024 * 1024,
                        "Terminal app produced excessive output",
                    )?;
                }
                Err(Errno::EINTR) => continue,
                Err(Errno::EAGAIN) | Err(Errno::EIO) => break,
                Err(error) => {
                    return Err(
                        io::Error::other(format!("Cannot read terminal output: {error}")).into(),
                    );
                }
            }
        }

        if self.status.is_none()
            && let Some(status) = self.child.try_wait()?
        {
            self.status = Some(status);
        }
        Ok(())
    }
}

impl Drop for Session {
    fn drop(&mut self) {
        if self.status.is_none() {
            let _ = self.child.kill();
            let _ = self.child.wait();
        }
    }
}

fn expect_from_start(session: &mut Session, text: &str) -> TestResult {
    session.expect(text, 0)
}

#[test]
fn terminal_integration() -> Result<(), Box<dyn std::error::Error>> {
    let fixture = Fixture::new()?;

    // Loading, all keyboard controls, player commands, and both resize paths.
    {
        let mut session = Session::new(&fixture, false, false, false, false)?;
        expect_from_start(&mut session, "Fixture lyric 00")?;
        expect_from_start(&mut session, "Fixture Song")?;
        // The artist is drawn in two color segments, so inspect the stable suffix.
        expect_from_start(&mut session, "Fixture Artist")?;
        session.require_raw()?;
        session.key_expect("\t", "Now playing")?;
        expect_from_start(&mut session, "Fixture Album")?;
        session.key_expect("\x1b[Z", "Fixture lyric 00")?;
        session.key_expect("\x1b[6~", " / 40")?;
        session.key_expect("\x1b[F", "Fixture lyric 39")?;
        session.key_expect("\x1b[H", "Fixture lyric 00")?;
        session.key_expect("\x1b[B", " / 40")?;
        session.key_expect("\x1b[C", "Now playing")?;
        session.key_expect("\x1b[D", "Fixture lyric")?;
        session.key_expect("f+", "Lyrics +0.25s")?;
        session.key_expect("-", "Synced lyrics")?;
        session.key_expect("]", "Lyrics +0.25s")?;
        session.key_expect("[", "Synced lyrics")?;
        session.key_expect("=", "Lyrics +0.25s")?;
        session.key_expect("0", "Synced lyrics")?;
        session.send(" nb")?;
        session.expect_commands(&fixture)?;
        let mut after = session.output.len();
        session.resize(6, 20)?;
        session.expect("Please make", after)?;
        after = session.output.len();
        session.resize(28, 120)?;
        session.expect("Fixture lyric", after)?;
        session.send("q")?;
        session.wait_exit(0)?;
    }

    // Monochrome selection remains visible, and Ctrl-C follows the SIGINT path.
    {
        let mut session = Session::new(&fixture, true, false, false, false)?;
        expect_from_start(&mut session, "Fixture lyric 01")?;
        require(
            contains_bytes(&session.output, b"\x1b[7m", 0),
            "Monochrome mode must visibly select the active lyric",
        )?;
        session.send("\x03")?;
        // There is intentionally no unsafe pre_exec controlling-terminal setup,
        // so deliver the signal that a controlling PTY would generate for ^C.
        session.signal(Signal::SIGINT)?;
        session.wait_exit(128 + Signal::SIGINT as i32)?;
    }

    // SIGTERM also restores the terminal and returns the conventional status.
    {
        let mut session = Session::new(&fixture, false, false, false, false)?;
        expect_from_start(&mut session, "Fixture lyric 00")?;
        session.signal(Signal::SIGTERM)?;
        session.wait_exit(128 + Signal::SIGTERM as i32)?;
    }

    // No player: the waiting screen is stable instead of redrawing continuously.
    {
        let mut session = Session::new(&fixture, false, false, false, true)?;
        expect_from_start(&mut session, "Waiting for music")?;
        expect_from_start(&mut session, "No active music player found.")?;
        session.expect_quiet(Duration::from_millis(250))?;
        session.send("q")?;
        session.wait_exit(0)?;
    }

    // Paused playback must likewise avoid redundant redraws.
    {
        let mut session = Session::new(&fixture, false, false, true, false)?;
        expect_from_start(&mut session, "Fixture lyric 00")?;
        session.expect_quiet(Duration::from_millis(350))?;
        session.send("q")?;
        session.wait_exit(0)?;
    }

    // Huge finite values exercise saturation in timing, duration, and scrolling.
    {
        let mut session = Session::new(&fixture, false, true, false, false)?;
        expect_from_start(&mut session, "Fixture lyric 39")?;
        session.key_expect("+", "Fixture lyric 39")?;
        session.key_expect("0", "Fixture lyric 39")?;
        session.send("q")?;
        session.wait_exit(0)?;
    }

    Ok(())
}
