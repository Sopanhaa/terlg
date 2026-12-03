use std::sync::Arc;
use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
use std::thread;
use std::time::{Duration, Instant};
use terminal_lyrics::lyrics_service::{
    HttpResponse, active_line, fetch_lyrics_with, parse_lrc, search_candidates,
};
use terminal_lyrics::models::{Cancel, LyricsResult, TimedLine, Track};

fn track(title: &str, artist: &str, duration: f64) -> Track {
    Track {
        title: title.to_owned(),
        artist: artist.to_owned(),
        duration,
        ..Track::default()
    }
}

fn default_track() -> Track {
    track("Song", "Artist", 0.0)
}

fn response(body: &str) -> HttpResponse {
    HttpResponse {
        status: 200,
        body: body.as_bytes().to_vec(),
        error: String::new(),
    }
}

fn fetch_bytes(body: &[u8], item: &Track) -> LyricsResult {
    let get = |_: &str, timeout: f64, _: Option<&Cancel>| {
        assert!(
            timeout > 0.0 && timeout <= 4.0,
            "request timeout must respect request/search limits"
        );
        HttpResponse {
            status: 200,
            body: body.to_vec(),
            error: String::new(),
        }
    };
    fetch_lyrics_with(item, None, &get)
}

fn fetch(body: &str) -> LyricsResult {
    fetch_bytes(body.as_bytes(), &default_track())
}

fn fetch_for(body: &str, item: &Track) -> LyricsResult {
    fetch_bytes(body.as_bytes(), item)
}

const EXACT: &str =
    r#"[{"id":1,"trackName":"Song","artistName":"Artist","syncedLyrics":"[00:01.00]First line"}]"#;
const COVER_TITLE: &str = "Habits - Vintage 1930's Jazz Tove Lo Cover ft. Haley Reinhart";

#[test]
fn lrc_parsing_and_active_line() {
    let parsed = parse_lrc(
        "metadata\r\n[00:02.5]Later\n[00:01.001][00:03.00]Repeated\n[ar:Artist]\n[00:04.999]  Last  ",
    );
    assert_eq!(parsed.len(), 4, "LRC repeats, metadata and CRLF");
    assert!((parsed[0].timestamp - 1.001).abs() < 1e-9);
    assert_eq!(parsed[0].text, "Repeated", "LRC millisecond precision");
    assert_eq!(parsed[1], TimedLine::new(2.5, "Later"));
    assert_eq!(parsed[2], TimedLine::new(3.0, "Repeated"), "LRC order");
    assert_eq!(parsed[3].text, "Last", "LRC trim");

    let simultaneous = parse_lrc("[00:01]Zebra\n[00:01]Alpha\n[00:02]Later");
    assert_eq!(simultaneous.len(), 3);
    assert_eq!(simultaneous[0].text, "Zebra");
    assert_eq!(
        simultaneous[1].text, "Alpha",
        "equal timestamps preserve their original order"
    );
    assert_eq!(
        active_line(&simultaneous, 1.0),
        1,
        "active line includes all equal timestamps"
    );
    assert_eq!(active_line(&parsed, 1.0), -1);
    assert_eq!(active_line(&parsed, 2.5), 1);
    assert_eq!(active_line(&[], 100.0), -1, "active line boundaries");
    assert!(
        parse_lrc("[000:01]bad\n[00:01.1234]bad\nplain").is_empty(),
        "malformed tags ignored"
    );

    let repeated = "[00:01]".repeat(1025);
    assert!(
        parse_lrc(&(repeated + "Repeating lyrics")).is_empty(),
        "LRC timestamp expansion per line is bounded"
    );
    let repeated = "[00:01]".repeat(32);
    assert!(
        parse_lrc(&(repeated + &"x".repeat(600_000))).is_empty(),
        "LRC total expanded lyric bytes are bounded"
    );
}

#[test]
fn candidate_derivation() {
    let candidates = search_candidates(&track(COVER_TITLE, "PostmodernJukebox", 0.0));
    assert_eq!(
        candidates.len(),
        4,
        "cover avoids noisy description queries"
    );
    assert_eq!(
        candidates[0],
        ("Habits".to_owned(), "PostmodernJukebox".to_owned()),
        "cover song query first"
    );
    assert_eq!(candidates[1].1, "Postmodern Jukebox");
    assert_eq!(candidates[2].1, "", "channel spacing before title fallback");

    let candidates = search_candidates(&track(
        "Artist // Song (Official Audio) – Uploader",
        "Channel",
        0.0,
    ));
    assert_eq!(
        candidates[0],
        ("Song".to_owned(), "Artist".to_owned()),
        "double slash video metadata"
    );

    let candidates = search_candidates(&track(
        "She & him - I Thought I Saw Your Face Today (Official Lyric Video) – SheandHimOfficial",
        "",
        0.0,
    ));
    assert_eq!(
        candidates[0],
        (
            "I Thought I Saw Your Face Today".to_owned(),
            "She & him".to_owned()
        ),
        "video qualifier stripped"
    );

    let candidates = search_candidates(&track("Song - Part Two", "Artist", 0.0));
    assert_eq!(candidates[0].0, "Song - Part Two");
    assert_eq!(
        candidates[0].1, "Artist",
        "ordinary dashed song preserves metadata"
    );

    let candidates = search_candidates(&track("Artist - Song - Acoustic Cover", "Uploader", 0.0));
    assert_eq!(
        candidates[0],
        ("Song".to_owned(), "Artist".to_owned()),
        "artist-first cover metadata"
    );
}

#[test]
fn exact_matches_and_query_encoding() {
    let calls = AtomicUsize::new(0);
    let mut item = track("Song & /?+", "Artist", 0.0);
    item.album = "An Album".to_owned();
    let get = |url: &str, _: f64, _: Option<&Cancel>| {
        calls.fetch_add(1, Ordering::Relaxed);
        assert!(
            url.contains("track_name=Song+%26+%2F%3F%2B"),
            "query percent encoding"
        );
        assert!(url.contains("album_name=An+Album"), "reliable album filter");
        response(
            r#"[{"trackName":"Song & /?+","artistName":"Artist","syncedLyrics":"[00:01]First"}]"#,
        )
    };
    let result = fetch_lyrics_with(&item, None, &get);
    assert_eq!(calls.load(Ordering::Relaxed), 1);
    assert_eq!(
        result.synced,
        vec![TimedLine::new(1.0, "First")],
        "exact match returns sync in one request"
    );

    let result = fetch(
        r#"[{"trackName":"Song","artistName":"Artist"},{"trackName":"Song","artistName":"Artist","syncedLyrics":"[00:01]Readable"}]"#,
    );
    assert_eq!(
        result.synced,
        vec![TimedLine::new(1.0, "Readable")],
        "ID-less empty duplicate does not hide readable record"
    );
}

#[test]
fn cover_and_plain_fallbacks() {
    let mut item = track(COVER_TITLE, "PostmodernJukebox", 0.0);
    item.album = "YouTube uploads".to_owned();
    let calls = AtomicUsize::new(0);
    let get = |url: &str, _: f64, _: Option<&Cancel>| {
        let call = calls.fetch_add(1, Ordering::Relaxed) + 1;
        assert!(url.contains("track_name=Habits"));
        assert!(!url.contains("album_name"), "derived title omits album");
        if call == 2 {
            response(
                r#"[{"trackName":"Habits","artistName":"Postmodern Jukebox","syncedLyrics":"[00:02]Cover line"}]"#,
            )
        } else {
            response("[]")
        }
    };
    let result = fetch_lyrics_with(&item, None, &get);
    assert_eq!(calls.load(Ordering::Relaxed), 2);
    assert_eq!(
        result.synced,
        vec![TimedLine::new(2.0, "Cover line")],
        "spaced uploader sync found in two requests"
    );

    let calls = AtomicUsize::new(0);
    let get = |url: &str, _: f64, _: Option<&Cancel>| {
        calls.fetch_add(1, Ordering::Relaxed);
        if !url.contains("artist_name") {
            response(
                r#"[{"trackName":"Habits (Stay High)","artistName":"Tove Lo","syncedLyrics":"[00:01]Original timing","plainLyrics":"First verse\n\nSecond verse"}]"#,
            )
        } else {
            response("[]")
        }
    };
    let result = fetch_lyrics_with(&item, None, &get);
    assert_eq!(calls.load(Ordering::Relaxed), 3);
    assert!(result.synced.is_empty());
    assert_eq!(
        result.plain,
        vec![
            "First verse".to_owned(),
            "".to_owned(),
            "Second verse".to_owned()
        ],
        "title-only subtitle fallback retains verses without unrelated timing"
    );

    let result = fetch(
        r#"[{"trackName":"Song","artistName":"Other Artist","syncedLyrics":"[00:01]First\n[00:02]Second"}]"#,
    );
    assert!(result.synced.is_empty());
    assert_eq!(
        result.plain,
        vec!["First".to_owned(), "Second".to_owned()],
        "derive readable fallback from other artist LRC"
    );

    let result =
        fetch(r#"[{"trackName":"Bad Song","artistName":"Artist","plainLyrics":"Unrelated"}]"#);
    assert!(!result.has_lyrics());
    assert_eq!(
        result.message, "Lyrics were not found.",
        "reject keyword-only title match"
    );

    let result = fetch(
        r#"[{"trackName":"Song","artistName":"Artist Tribute Band","syncedLyrics":"[00:01]Tribute"}]"#,
    );
    assert!(result.synced.is_empty());
    assert_eq!(
        result.plain,
        vec!["Tribute".to_owned()],
        "reject keyword-only artist sync"
    );

    let calls = AtomicUsize::new(0);
    let get = |_: &str, _: f64, _: Option<&Cancel>| {
        if calls.fetch_add(1, Ordering::Relaxed) == 0 {
            response(
                r#"[{"id":1,"trackName":"Song (Live)","artistName":"Artist","syncedLyrics":"[00:01]Live"}]"#,
            )
        } else {
            response(EXACT)
        }
    };
    let result = fetch_lyrics_with(&default_track(), None, &get);
    assert_eq!(calls.load(Ordering::Relaxed), 2);
    assert_eq!(
        result.synced,
        vec![TimedLine::new(1.0, "First line")],
        "later exact title beats same-artist live subtitle"
    );

    let result = fetch_for(
        r#"[{"trackName":"Habits","artistName":"Scott Bradlee's Postmodern Jukebox","syncedLyrics":"[00:07]Cover"}]"#,
        &item,
    );
    assert_eq!(
        result.synced,
        vec![TimedLine::new(7.0, "Cover")],
        "band owner prefix matches uploader"
    );
}

#[test]
fn readable_record_selection() {
    let item = track("Song", "Artist", 180.0);
    let result = fetch_for(
        r#"[{"id":1,"trackName":"Song","artistName":"Artist","duration":180,"syncedLyrics":"not lrc"},{"id":2,"trackName":"Song","artistName":"Artist","duration":181,"plainLyrics":"Readable recovery"}]"#,
        &item,
    );
    assert_eq!(
        result.plain,
        vec!["Readable recovery".to_owned()],
        "an unreadable timed record must not outrank readable lyrics"
    );

    let calls = AtomicUsize::new(0);
    let get = |url: &str, _: f64, _: Option<&Cancel>| {
        calls.fetch_add(1, Ordering::Relaxed);
        if url.contains("artist_name") {
            response(
                r#"[{"trackName":"Song","artistName":"Artist","duration":180,"syncedLyrics":"not lrc"}]"#,
            )
        } else {
            response(EXACT)
        }
    };
    let result = fetch_lyrics_with(&item, None, &get);
    assert_eq!(calls.load(Ordering::Relaxed), 2);
    assert_eq!(
        result.synced,
        vec![TimedLine::new(1.0, "First line")],
        "an invalid timed response must not stop fallback searches"
    );
}

#[test]
fn duration_ranking() {
    let mut item = track("Song", "Artist", 180.0);
    item.album = "Video album".to_owned();
    let result = fetch_for(
        r#"[{"id":1,"trackName":"Song","artistName":"Artist","albumName":"Video album","duration":240,"syncedLyrics":"[00:10]Wrong arrangement"},{"id":2,"trackName":"Song","artistName":"Artist","duration":180.5,"syncedLyrics":"[00:02]Right arrangement"}]"#,
        &item,
    );
    assert_eq!(
        result.synced,
        vec![TimedLine::new(2.0, "Right arrangement")],
        "duration beats album match"
    );

    let result = fetch_for(
        r#"[{"trackName":"Song","artistName":"Artist","duration":180,"plainLyrics":"Untimed duplicate"},{"trackName":"Song","artistName":"Artist","duration":181,"syncedLyrics":"[00:02]Timed"}]"#,
        &item,
    );
    assert_eq!(
        result.synced,
        vec![TimedLine::new(2.0, "Timed")],
        "timed within tolerance beats untimed duplicate"
    );

    let result = fetch_for(
        r#"[{"trackName":"Song","artistName":"Other","duration":180,"syncedLyrics":"[00:01]Other"},{"trackName":"Song","artistName":"Artist","duration":181,"syncedLyrics":"[00:03]Expected"}]"#,
        &item,
    );
    assert_eq!(
        result.synced,
        vec![TimedLine::new(3.0, "Expected")],
        "duration cannot override performer"
    );

    let result = fetch_for(
        r#"[{"trackName":"Song","artistName":"Artist","duration":240,"syncedLyrics":"[00:10]Wrong"},{"trackName":"Song","artistName":"Artist","duration":"nan","syncedLyrics":"[00:02]Unknown"}]"#,
        &item,
    );
    assert_eq!(
        result.synced,
        vec![TimedLine::new(2.0, "Unknown")],
        "unknown duration beats known mismatch"
    );

    let result = fetch_for(
        r#"[{"trackName":"Song","artistName":"Artist","duration":240,"syncedLyrics":"[00:10]Wrong arrangement"}]"#,
        &item,
    );
    assert!(result.synced.is_empty());
    assert_eq!(
        result.plain,
        vec!["Wrong arrangement".to_owned()],
        "known timing mismatches fall back to unsynchronized lyrics"
    );

    let calls = AtomicUsize::new(0);
    let get = |_: &str, _: f64, _: Option<&Cancel>| {
        if calls.fetch_add(1, Ordering::Relaxed) == 0 {
            response(
                r#"[{"id":1,"trackName":"Song","artistName":"Artist","duration":240,"syncedLyrics":"[00:10]Wrong"}]"#,
            )
        } else {
            response(
                r#"[{"id":2,"trackName":"Song","artistName":"Artist","duration":180,"syncedLyrics":"[00:02]Right"}]"#,
            )
        }
    };
    let result = fetch_lyrics_with(&item, None, &get);
    assert_eq!(calls.load(Ordering::Relaxed), 2);
    assert_eq!(
        result.synced,
        vec![TimedLine::new(2.0, "Right")],
        "mismatched duration continues fallbacks"
    );
}

#[test]
fn json_and_unicode() {
    let result = fetch_for(
        r#"[{"trackName":"S\u00f3ng","artistName":"\u00c1RTIST","syncedLyrics":"[00:01]\u1781\u17d2\u1798\u17c2\u179a \ud83c\udfb5 \/ \" \\ \t"}]"#,
        &track("Sóng", "ártist", 0.0),
    );
    assert_eq!(result.synced.len(), 1);
    assert_eq!(
        result.synced[0].text, "ខ្មែរ 🎵 / \" \\",
        "Unicode escapes, surrogate pair and JSON escapes"
    );

    let result = fetch_for(
        r#"[{"trackName":"Stra\u00dfe","artistName":"Artist","plainLyrics":"Unicode casefold"}]"#,
        &track("STRASSE", "Artist", 0.0),
    );
    assert_eq!(
        result.plain,
        vec!["Unicode casefold".to_owned()],
        "Unicode case-fold expansion"
    );

    for malformed in [
        "[".to_owned(),
        r#"[{"trackName":"Song","plainLyrics":"\ud800"}]"#.to_owned(),
        r#"[{"x":01}]"#.to_owned(),
        r#"[{"x":1e}]"#.to_owned(),
        "[] trailing".to_owned(),
    ] {
        let result = fetch(&malformed);
        assert!(
            !result.has_lyrics(),
            "malformed JSON produced lyrics: {malformed}"
        );
        assert!(
            result.message.contains("response"),
            "malformed JSON is reported: {}",
            result.message
        );
    }

    let mut invalid = b"[{\"plainLyrics\":\"".to_vec();
    invalid.push(0xff);
    invalid.extend_from_slice(b"\"}]");
    assert!(!fetch_bytes(&invalid, &default_track()).message.is_empty());

    let nested = format!("{}null{}", "[".repeat(70), "]".repeat(70));
    assert!(
        fetch(&nested).message.contains("complexity"),
        "JSON depth bounded"
    );
    assert!(
        fetch(&" ".repeat(8 * 1024 * 1024 + 1))
            .message
            .contains("size limit"),
        "JSON response size bounded"
    );
}

#[test]
fn errors_retries_and_cancellation() {
    let calls = AtomicUsize::new(0);
    let get = |_: &str, _: f64, _: Option<&Cancel>| {
        if calls.fetch_add(1, Ordering::Relaxed) == 0 {
            HttpResponse::new(503, Vec::new(), "")
        } else {
            response(EXACT)
        }
    };
    let result = fetch_lyrics_with(&default_track(), None, &get);
    assert_eq!(
        calls.load(Ordering::Relaxed),
        2,
        "temporary HTTP error retried"
    );
    assert!(result.has_lyrics());

    let calls = AtomicUsize::new(0);
    let get = |_: &str, _: f64, _: Option<&Cancel>| {
        calls.fetch_add(1, Ordering::Relaxed);
        HttpResponse::new(503, Vec::new(), "")
    };
    let result = fetch_lyrics_with(&default_track(), None, &get);
    assert_eq!(calls.load(Ordering::Relaxed), 3, "retry attempts bounded");
    assert!(result.message.contains("503"));

    let calls = AtomicUsize::new(0);
    let get = |_: &str, _: f64, _: Option<&Cancel>| {
        calls.fetch_add(1, Ordering::Relaxed);
        HttpResponse::new(0, Vec::new(), "Network is unreachable")
    };
    let result = fetch_lyrics_with(&default_track(), None, &get);
    assert_eq!(calls.load(Ordering::Relaxed), 3);
    assert!(
        result.message.contains("Network is unreachable"),
        "offline failures are bounded and preserve the network error"
    );

    let calls = AtomicUsize::new(0);
    let get = |_: &str, _: f64, _: Option<&Cancel>| {
        calls.fetch_add(1, Ordering::Relaxed);
        HttpResponse::new(429, Vec::new(), "")
    };
    let result = fetch_lyrics_with(&default_track(), None, &get);
    assert_eq!(
        calls.load(Ordering::Relaxed),
        1,
        "rate limit does not retry"
    );
    assert!(result.message.contains("rate limiting"));

    let get = |_: &str, _: f64, _: Option<&Cancel>| HttpResponse::new(404, Vec::new(), "");
    let result = fetch_lyrics_with(&default_track(), None, &get);
    assert_eq!(
        result.message, "Lyrics were not found.",
        "404 is empty result"
    );

    let calls = AtomicUsize::new(0);
    let get = |_: &str, _: f64, _: Option<&Cancel>| {
        if calls.fetch_add(1, Ordering::Relaxed) == 0 {
            response(
                r#"[{"trackName":"Song","artistName":"Other","plainLyrics":"Readable fallback"}]"#,
            )
        } else {
            HttpResponse::new(503, Vec::new(), "")
        }
    };
    let result = fetch_lyrics_with(&default_track(), None, &get);
    assert_eq!(calls.load(Ordering::Relaxed), 2);
    assert_eq!(
        result.plain,
        vec!["Readable fallback".to_owned()],
        "optional failure preserves fallback and skips retry"
    );

    let cancel: Cancel = Arc::new(AtomicBool::new(true));
    let calls = AtomicUsize::new(0);
    let get = |_: &str, _: f64, _: Option<&Cancel>| {
        calls.fetch_add(1, Ordering::Relaxed);
        response(EXACT)
    };
    let result = fetch_lyrics_with(&default_track(), Some(&cancel), &get);
    assert_eq!(
        calls.load(Ordering::Relaxed),
        0,
        "pre-cancellation makes no request"
    );
    assert!(!result.has_lyrics());
    assert!(result.message.is_empty());

    cancel.store(false, Ordering::Relaxed);
    let get = |_: &str, _: f64, _: Option<&Cancel>| {
        cancel.store(true, Ordering::Relaxed);
        response(EXACT)
    };
    let result = fetch_lyrics_with(&default_track(), Some(&cancel), &get);
    assert!(!result.has_lyrics());
    assert!(
        result.message.is_empty(),
        "cancellation during response discards result"
    );

    cancel.store(false, Ordering::Relaxed);
    let start = Instant::now();
    let stop_flag = Arc::clone(&cancel);
    let stop = thread::spawn(move || {
        thread::sleep(Duration::from_millis(50));
        stop_flag.store(true, Ordering::Relaxed);
    });
    let calls = AtomicUsize::new(0);
    let get = |_: &str, _: f64, _: Option<&Cancel>| {
        calls.fetch_add(1, Ordering::Relaxed);
        HttpResponse::new(503, Vec::new(), "")
    };
    let result = fetch_lyrics_with(&default_track(), Some(&cancel), &get);
    stop.join().unwrap();
    assert_eq!(calls.load(Ordering::Relaxed), 1);
    assert!(result.message.is_empty());
    assert!(
        start.elapsed() < Duration::from_millis(300),
        "retry backoff responds promptly to cancellation"
    );
}
