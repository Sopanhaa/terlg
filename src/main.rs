#![forbid(unsafe_code)]

use std::io::IsTerminal;
use terminal_lyrics::process::command_exists;
use terminal_lyrics::ui::{Options, live};

fn help() {
    println!(
        "Terminal Lyrics — Rust Linux lyrics viewer\n\n\
Usage: terminal-lyrics [--player NAME] [--refresh SECONDS] [--offset SECONDS]\n\n\
  --player NAME      Choose an MPRIS player, e.g. brave, spotify, or vlc\n\
  --refresh SECONDS  Playback polling interval (default 0.5; minimum 0.1)\n\
  --offset SECONDS   Positive values advance the lyrics (default 0)\n\
  -h, --help         Show this help\n\n\
Keys: q quit, Space play/pause, n/b next/previous, Tab switch view,\n\
      arrows scroll, f follow, ]/[ adjust timing, 0 reset timing."
    );
}

fn number(option: &str, value: &str) -> Result<f64, String> {
    value
        .parse::<f64>()
        .ok()
        .filter(|value| value.is_finite())
        .ok_or_else(|| format!("{option} requires a finite number of seconds."))
}

fn run() -> Result<i32, String> {
    let mut options = Options::default();
    let arguments: Vec<String> = std::env::args().skip(1).collect();
    let mut index = 0;
    while index < arguments.len() {
        let argument = &arguments[index];
        if argument == "--help" || argument == "-h" {
            help();
            return Ok(0);
        }
        let (name, inline_value) = argument
            .split_once('=')
            .map_or((argument.as_str(), None), |(name, value)| {
                (name, Some(value))
            });
        if !matches!(name, "--player" | "--refresh" | "--offset") {
            return Err(format!("Unknown option: {argument}. Use --help for usage."));
        }
        let value = if let Some(value) = inline_value {
            value
        } else {
            index += 1;
            arguments
                .get(index)
                .map(String::as_str)
                .ok_or_else(|| format!("{name} requires a value."))?
        };
        match name {
            "--player" => {
                if value.is_empty() {
                    return Err("--player requires a nonempty player name.".to_owned());
                }
                options.player = value.to_owned();
            }
            "--refresh" => options.refresh = number(name, value)?,
            "--offset" => options.offset = number(name, value)?,
            _ => unreachable!(),
        }
        index += 1;
    }
    if options.refresh < 0.1 {
        return Err("--refresh must be at least 0.1 seconds.".to_owned());
    }
    for dependency in ["playerctl", "curl"] {
        if !command_exists(dependency) {
            return Err(format!(
                "{dependency} is missing. Install it first; see README.md."
            ));
        }
    }
    if !std::io::stdin().is_terminal() || !std::io::stdout().is_terminal() {
        return Err("Run Terminal Lyrics in an interactive terminal.".to_owned());
    }
    live(&options)
}

fn main() {
    match run() {
        Ok(code) => std::process::exit(code),
        Err(error) => {
            eprintln!("terminal-lyrics: {error}");
            std::process::exit(1);
        }
    }
}
