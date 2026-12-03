use terminal_lyrics::models::{Track, lowercase, monotonic_seconds, trim};
use terminal_lyrics::playback_clock::PlaybackClock;
use terminal_lyrics::player::parse_metadata;

fn near(value: Option<f64>, expected: f64) {
    let value = value.expect("expected a playback position");
    assert!((value - expected).abs() < 1e-8, "{value} != {expected}");
}

fn metadata(fields: &[&str]) -> String {
    fields.join("\u{1f}")
}

fn sample_track() -> Track {
    Track {
        title: "Song".into(),
        artist: "Artist".into(),
        album: "Album".into(),
        player: "brave".into(),
        duration: 200.0,
        track_id: "/track/1".into(),
    }
}

#[test]
fn parses_player_metadata() {
    let sample = parse_metadata(
        &metadata(&[
            "Song",
            "Artist",
            "Album",
            "brave",
            "Playing",
            "12345678",
            "240000000",
            "/track/1",
        ]),
        "",
    )
    .unwrap();
    assert_eq!(sample.track.title, "Song");
    assert_eq!(sample.track.artist, "Artist");
    assert_eq!(sample.track.album, "Album");
    assert_eq!(sample.track.player, "brave");
    assert_eq!(sample.track.track_id, "/track/1");
    assert_eq!(sample.track.duration, 240.0);
    assert_eq!(sample.status, "Playing");
    near(sample.position, 12.345678);

    let empty = parse_metadata(
        &metadata(&["Song", "", "", "", "Paused", "", "", ""]),
        "vlc",
    )
    .unwrap();
    assert!(empty.track.artist.is_empty() && empty.track.album.is_empty());
    assert_eq!(empty.track.player, "vlc");
    assert_eq!(empty.track.duration, 0.0);
    assert_eq!(empty.position, None);
    near(
        parse_metadata(
            &metadata(&["Song", "Artist", "", "", "Playing", "0", "0", ""]),
            "",
        )
        .unwrap()
        .position,
        0.0,
    );

    for invalid in [
        "", "unknown", "nan", "inf", "-inf", "-1000000", "1oops", "0x10",
    ] {
        let bad = parse_metadata(
            &metadata(&["Song", "Artist", "", "", "Playing", invalid, invalid, ""]),
            "",
        )
        .unwrap();
        assert_eq!(bad.position, None, "invalid timing: {invalid}");
        assert_eq!(bad.track.duration, 0.0);
    }
    assert_eq!(
        parse_metadata(
            &metadata(&[
                "First\nSecond",
                "Artist",
                "",
                "brave",
                "Playing",
                "1e6",
                "2.5e6",
                "",
            ]),
            "",
        )
        .unwrap()
        .track
        .title,
        "First\nSecond"
    );
    near(
        parse_metadata(
            &metadata(&["Song", "Artist", "", "", "Playing", "1e6", "", ""]),
            "",
        )
        .unwrap()
        .position,
        1.0,
    );
    assert!(
        parse_metadata(
            &metadata(&["", "Artist", "", "", "Playing", "0", "0", ""]),
            "",
        )
        .unwrap_err()
        .contains("No song")
    );
    assert!(parse_metadata("Song\u{1f}Artist", "").is_err());
    assert!(
        parse_metadata(
            &(metadata(&[
                "Song",
                "Artist",
                "Album",
                "brave",
                "Playing",
                "12345678",
                "240000000",
                "/track/1",
                "extra",
            ])),
            "",
        )
        .is_err()
    );
}

#[test]
fn track_identity_and_unicode_helpers_match() {
    let first = sample_track();
    let mut second = Track {
        title: "SONG".into(),
        artist: "ARTIST".into(),
        album: "ALBUM".into(),
        player: "vlc".into(),
        duration: 201.0,
        track_id: "/track/2".into(),
    };
    assert_eq!(first.key(), second.key());
    assert_ne!(first.lyrics_key(), second.lyrics_key());
    second.duration = 200.49;
    assert_eq!(first.lyrics_key(), second.lyrics_key());
    second.duration = 200.5;
    assert_eq!(first.lyrics_key(), second.lyrics_key());
    let mut first_odd = first.clone();
    first_odd.duration = 202.0;
    second.duration = 201.5;
    assert_eq!(first_odd.lyrics_key(), second.lyrics_key());
    for duration in [-1.0, f64::INFINITY, f64::NAN] {
        second.duration = duration;
        let zero = Track {
            duration: 0.0,
            ..first.clone()
        };
        assert_eq!(zero.lyrics_key(), second.lyrics_key());
    }
    let left = Track {
        title: "a:b".into(),
        artist: "c".into(),
        ..Track::default()
    };
    let right = Track {
        title: "a".into(),
        artist: "b:c".into(),
        ..Track::default()
    };
    assert_ne!(left.key(), right.key());
    assert_eq!(trim(" \t First\nSecond \r\n"), "First\nSecond");
    assert_eq!(lowercase("CAFÉ Straße"), "café strasse");
    assert_eq!(trim("\u{3000}Song\u{a0}"), "Song");
}

#[test]
fn playback_clock_interpolates_and_handles_seeks() {
    let track = Track {
        album: String::new(),
        duration: 0.0,
        ..sample_track()
    };
    let mut clock = PlaybackClock::new();
    clock.update(&track, Some(10.0), "Playing", 100.0);
    near(clock.position_at(102.75), 12.75);
    near(clock.position_at(99.0), 10.0);
    clock.update(&track, None, "Playing", 105.0);
    near(clock.position_at(107.0), 17.0);
    clock.update(&track, None, "Paused", 107.0);
    near(clock.position_at(110.0), 17.0);
    clock.update(&track, None, "Playing", 110.0);
    near(clock.position_at(112.0), 19.0);
    for status in ["Paused", "Stopped"] {
        clock.update(&track, Some(15.0), status, 100.0);
        near(clock.position_at(120.0), 15.0);
    }
    clock.update(&track, Some(30.0), "Playing", 100.0);
    clock.update(&track, Some(2.0), "Playing", 105.0);
    near(clock.position_at(106.0), 3.0);
    clock.update(&track, Some(60.0), "Playing", 107.0);
    near(clock.position_at(108.0), 61.0);
    clock.update(&track, Some(10.0), "Playing", 110.0);
    clock.update(&track, Some(10.0), "Playing", 111.0);
    near(clock.position_at(112.0), 11.0);

    for changed in [
        Track {
            title: "Other".into(),
            ..track.clone()
        },
        Track {
            player: "vlc".into(),
            ..track.clone()
        },
        Track {
            track_id: "/track/2".into(),
            ..track.clone()
        },
    ] {
        clock.update(&track, Some(10.0), "Playing", 100.0);
        clock.update(&changed, None, "Playing", 105.0);
        assert_eq!(clock.position_at(110.0), None);
    }
    let mut unknown = PlaybackClock::new();
    unknown.update(&track, None, "Playing", 100.0);
    assert_eq!(unknown.position_at(110.0), None);
    let short_track = Track {
        duration: 12.0,
        ..track
    };
    clock.update(&short_track, Some(10.0), "Playing", 100.0);
    near(clock.position_at(110.0), 12.0);
    clock.update(&short_track, Some(f64::NAN), "Paused", 111.0);
    near(clock.position_at(115.0), 12.0);
    assert!(monotonic_seconds() > 0.0);
}
