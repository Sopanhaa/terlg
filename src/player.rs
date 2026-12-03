use crate::models::{Track, trim};
use crate::process::run_process;

const SEPARATOR: char = '\u{1f}';

#[derive(Clone, Debug, Default, PartialEq)]
pub struct PlayerSample {
    pub track: Track,
    pub position: Option<f64>,
    pub status: String,
}

fn seconds(text: &str) -> Option<f64> {
    if text.is_empty() {
        return None;
    }
    let value = text.parse::<f64>().ok()?;
    (value.is_finite() && value >= 0.0).then_some(value / 1_000_000.0)
}

pub fn run_playerctl(args: &[String], player: &str) -> Result<String, String> {
    let mut command = vec!["playerctl".to_owned()];
    if !player.is_empty() {
        command.push("--player".to_owned());
        command.push(player.to_owned());
    }
    command.extend_from_slice(args);
    let result = run_process(&command, 2.0, None);
    if result.timed_out {
        return Err("The music player did not respond within 2 seconds.".to_owned());
    }
    if result.exit_code != 0 {
        let message = trim(&String::from_utf8_lossy(&result.error));
        return Err(if message.is_empty() {
            "No active music player found.".to_owned()
        } else {
            message
        });
    }
    let output = String::from_utf8_lossy(&result.output);
    Ok(output.trim_end_matches(['\r', '\n']).to_owned())
}

pub fn parse_metadata(metadata: &str, player: &str) -> Result<PlayerSample, String> {
    let fields: Vec<String> = metadata.split(SEPARATOR).map(trim).collect();
    if fields.first().is_none_or(|title| title.is_empty()) {
        return Err("No song is currently playing.".to_owned());
    }
    if fields.len() != 8 {
        return Err("Could not read the player's song metadata.".to_owned());
    }
    Ok(PlayerSample {
        track: Track {
            title: fields[0].clone(),
            artist: fields[1].clone(),
            album: fields[2].clone(),
            player: if fields[3].is_empty() {
                player.to_owned()
            } else {
                fields[3].clone()
            },
            duration: seconds(&fields[6]).unwrap_or(0.0),
            track_id: fields[7].clone(),
        },
        position: seconds(&fields[5]),
        status: fields[4].clone(),
    })
}

pub fn current_track(player: &str) -> Result<PlayerSample, String> {
    const FIELDS: [&str; 8] = [
        "title",
        "artist",
        "album",
        "playerName",
        "status",
        "position",
        "mpris:length",
        "mpris:trackid",
    ];
    let format = FIELDS
        .iter()
        .map(|field| format!("{{{{{field}}}}}"))
        .collect::<Vec<_>>()
        .join(&SEPARATOR.to_string());
    let metadata = run_playerctl(
        &["metadata".to_owned(), "--format".to_owned(), format],
        player,
    )?;
    parse_metadata(&metadata, player)
}
