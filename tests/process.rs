use std::sync::Arc;
use std::sync::atomic::{AtomicBool, Ordering};
use std::thread;
use std::time::Duration;
use terminal_lyrics::models::monotonic_seconds;
use terminal_lyrics::process::{command_exists, run_process};

fn args(values: &[&str]) -> Vec<String> {
    values.iter().map(|value| (*value).to_owned()).collect()
}

#[test]
fn commands_run_without_a_shell_and_capture_both_streams() {
    assert!(command_exists("sh"));
    assert!(!command_exists("/tmp"));
    assert!(!command_exists("terminal-lyrics-nonexistent-command"));

    let result = run_process(
        &args(&["/bin/printf", "%s", "$(echo unsafe); 'hello' & literal"]),
        2.0,
        None,
    );
    assert_eq!(result.exit_code, 0);
    assert_eq!(result.output, b"$(echo unsafe); 'hello' & literal");

    let result = run_process(
        &args(&["/bin/sh", "-c", "printf output; printf error >&2; exit 7"]),
        2.0,
        None,
    );
    assert_eq!(result.exit_code, 7);
    assert_eq!(result.output, b"output");
    assert_eq!(result.error, b"error");

    let result = run_process(&args(&["terminal-lyrics-nonexistent-command"]), 2.0, None);
    assert_ne!(result.exit_code, 0);
    assert!(!result.error.is_empty());
    assert_ne!(run_process(&[], 2.0, None).exit_code, 0);
    assert_ne!(
        run_process(&["/bin/printf".into(), "a\0b".into()], 2.0, None).exit_code,
        0
    );
}

#[test]
fn subprocess_timeout_and_cancellation_kill_process_groups() {
    let start = monotonic_seconds();
    let result = run_process(&args(&["/bin/sh", "-c", "sleep 10"]), 0.06, None);
    assert!(result.timed_out);
    assert_ne!(result.exit_code, 0);
    assert!(monotonic_seconds() - start < 1.0);

    let cancel = Arc::new(AtomicBool::new(false));
    let canceller = thread::spawn({
        let cancel = Arc::clone(&cancel);
        move || {
            thread::sleep(Duration::from_millis(30));
            cancel.store(true, Ordering::Relaxed);
        }
    });
    let start = monotonic_seconds();
    let result = run_process(&args(&["/bin/sh", "-c", "sleep 10"]), 10.0, Some(&cancel));
    canceller.join().unwrap();
    assert!(result.cancelled);
    assert_ne!(result.exit_code, 0);
    assert!(monotonic_seconds() - start < 1.0);

    let result = run_process(&args(&["/bin/printf", "must not run"]), 2.0, Some(&cancel));
    assert!(result.cancelled);
    assert!(result.output.is_empty());
}

#[test]
fn subprocess_output_is_bounded() {
    let result = run_process(
        &args(&["/bin/sh", "-c", "head -c 8500000 /dev/zero"]),
        3.0,
        None,
    );
    assert_ne!(result.exit_code, 0);
    assert!(String::from_utf8_lossy(&result.error).contains("size limit"));
}
