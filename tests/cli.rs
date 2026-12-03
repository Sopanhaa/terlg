use std::process::Command;

fn binary() -> &'static str {
    env!("CARGO_BIN_EXE_terminal-lyrics")
}

fn expect_failure(expected: &str, arguments: &[&str]) {
    let output = Command::new(binary()).args(arguments).output().unwrap();
    assert!(
        !output.status.success(),
        "invalid arguments succeeded: {arguments:?}"
    );
    let error = String::from_utf8_lossy(&output.stderr);
    assert!(
        error.contains(expected),
        "expected {expected:?}, got {error:?}"
    );
}

#[test]
fn help_documents_player_selection() {
    let output = Command::new(binary()).arg("--help").output().unwrap();
    assert!(output.status.success());
    assert!(String::from_utf8_lossy(&output.stdout).contains("--player"));
}

#[test]
fn invalid_command_line_values_are_rejected() {
    expect_failure("at least 0.1", &["--refresh", "0.01"]);
    expect_failure("finite number", &["--refresh", "nan"]);
    expect_failure("finite number", &["--offset", "inf"]);
    expect_failure("finite number", &["--offset", "1abc"]);
    expect_failure("requires a value", &["--player"]);
    expect_failure("nonempty player", &["--player="]);
    expect_failure("Unknown option", &["--unknown"]);
}
