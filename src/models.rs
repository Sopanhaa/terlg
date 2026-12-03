use std::sync::Arc;
use std::sync::atomic::AtomicBool;
use std::time::Instant;

pub type Cancel = Arc<AtomicBool>;

#[derive(Clone, Debug, Default, PartialEq)]
pub struct Track {
    pub title: String,
    pub artist: String,
    pub album: String,
    pub player: String,
    pub duration: f64,
    pub track_id: String,
}

#[derive(Clone, Debug, PartialEq)]
pub struct TimedLine {
    pub timestamp: f64,
    pub text: String,
}

impl TimedLine {
    pub fn new(timestamp: f64, text: impl Into<String>) -> Self {
        Self {
            timestamp,
            text: text.into(),
        }
    }
}

#[derive(Clone, Debug, Default, PartialEq)]
pub struct LyricsResult {
    pub synced: Vec<TimedLine>,
    pub plain: Vec<String>,
    pub message: String,
}

impl LyricsResult {
    pub fn has_lyrics(&self) -> bool {
        !self.synced.is_empty() || !self.plain.is_empty()
    }
}

impl Track {
    /// Identity used for track comparisons; player and timing are intentionally excluded.
    pub fn key(&self) -> String {
        [
            field(&lowercase(&self.title)),
            field(&lowercase(&self.artist)),
            field(&lowercase(&self.album)),
        ]
        .concat()
    }

    /// Lyrics are recording-specific, so the cache also includes rounded duration.
    pub fn lyrics_key(&self) -> String {
        let rounded = if self.duration.is_finite() && self.duration > 0.0 {
            // f64::round_ties_even matches the existing cache identity behavior.
            self.duration.round_ties_even()
        } else {
            0.0
        };
        self.key() + &field(&format!("{rounded:.0}"))
    }
}

fn field(value: &str) -> String {
    format!("{}:{value}", value.len())
}

pub fn monotonic_seconds() -> f64 {
    static START: std::sync::OnceLock<Instant> = std::sync::OnceLock::new();
    START.get_or_init(Instant::now).elapsed().as_secs_f64()
}

pub fn trim(text: &str) -> String {
    text.trim_matches(|c: char| c.is_whitespace() || ('\u{1c}'..='\u{1f}').contains(&c))
        .to_owned()
}

/// Unicode lowercase plus the full case-fold expansions used for track matching.
pub fn lowercase(text: &str) -> String {
    let mut result = String::with_capacity(text.len());
    for c in text.chars() {
        match c {
            '\u{00df}' | '\u{1e9e}' => result.push_str("ss"),
            '\u{03c2}' => result.push('\u{03c3}'),
            _ => result.extend(c.to_lowercase()),
        }
    }
    result
}
