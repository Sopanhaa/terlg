use crate::models::{Track, lowercase, monotonic_seconds};

#[derive(Debug, Default)]
pub struct PlaybackClock {
    identity: String,
    position: Option<f64>,
    sampled_at: f64,
    duration: f64,
    playing: bool,
}

impl PlaybackClock {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn update(&mut self, track: &Track, sample: Option<f64>, status: &str, now: f64) {
        let identity = format!(
            "{}:{}{}:{}{}",
            track.player.len(),
            track.player,
            track.track_id.len(),
            track.track_id,
            track.key()
        );
        let previous = (identity == self.identity)
            .then(|| self.position_at(now))
            .flatten();
        self.position = match sample {
            Some(value) if value.is_finite() && value >= 0.0 => Some(value),
            _ => previous,
        };
        self.identity = identity;
        self.sampled_at = now;
        self.playing = lowercase(status) == "playing";
        self.duration = if track.duration.is_finite() && track.duration > 0.0 {
            track.duration
        } else {
            0.0
        };
    }

    pub fn update_now(&mut self, track: &Track, sample: Option<f64>, status: &str) {
        self.update(track, sample, status, monotonic_seconds());
    }

    pub fn position(&self) -> Option<f64> {
        self.position_at(monotonic_seconds())
    }

    pub fn position_at(&self, now: f64) -> Option<f64> {
        let sampled = self.position?;
        let elapsed = if self.playing {
            (now - self.sampled_at).max(0.0)
        } else {
            0.0
        };
        let value = sampled + elapsed;
        Some(if self.duration > 0.0 {
            value.min(self.duration)
        } else {
            value
        })
    }
}
