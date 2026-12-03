use crate::models::{Cancel, LyricsResult, TimedLine, Track, lowercase, monotonic_seconds, trim};
use crate::process::run_process;
use serde_json::Value;
use std::collections::{BTreeSet, HashMap};
use std::io::{self, Read};
use std::sync::atomic::Ordering;
use std::thread;
use std::time::Duration;

const REQUEST_TIMEOUT: f64 = 4.0;
const SEARCH_TIMEOUT: f64 = 15.0;
const MAXIMUM_JSON_SIZE: usize = 8 * 1024 * 1024;
const MAXIMUM_JSON_DEPTH: usize = 64;
const MAXIMUM_JSON_NODES: usize = 200_000;
const SEARCH_TIMEOUT_MESSAGE: &str = "Lyrics search timed out. Please try again.";

pub type HttpGet<'a> = dyn Fn(&str, f64, Option<&Cancel>) -> HttpResponse + Send + Sync + 'a;

#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct HttpResponse {
    pub status: i32,
    pub body: Vec<u8>,
    pub error: String,
}

impl HttpResponse {
    pub fn new(status: i32, body: impl Into<Vec<u8>>, error: impl Into<String>) -> Self {
        Self {
            status,
            body: body.into(),
            error: error.into(),
        }
    }
}

fn cancelled(cancel: Option<&Cancel>) -> bool {
    cancel.is_some_and(|flag| flag.load(Ordering::Relaxed))
}

fn folded(text: &str, alphanumeric_only: bool) -> String {
    let folded = lowercase(text);
    if alphanumeric_only {
        folded.chars().filter(|c| c.is_alphanumeric()).collect()
    } else {
        folded
    }
}

fn normalized(text: &str) -> String {
    folded(text, true)
}

fn space(byte: u8) -> bool {
    matches!(byte, b' ' | b'\t' | b'\n' | 0x0b | 0x0c | b'\r')
}

fn strip_video_qualifiers(text: &str) -> String {
    let bytes = text.as_bytes();
    let mut result = String::with_capacity(text.len());
    let mut copied_until = 0;
    let mut index = 0;

    while index < bytes.len() {
        if bytes[index] != b'(' && bytes[index] != b'[' {
            index += 1;
            continue;
        }
        let Some(relative_end) = bytes[index + 1..]
            .iter()
            .position(|byte| *byte == b')' || *byte == b']')
        else {
            break;
        };
        let end = index + 1 + relative_end;
        let inside = lowercase(&text[index + 1..end]);
        let qualifier = ["official", "lyric", "audio", "video", "visualizer"]
            .iter()
            .any(|word| inside.contains(word));
        if qualifier {
            result.push_str(&text[copied_until..index]);
            while result.as_bytes().last().is_some_and(|byte| space(*byte)) {
                result.pop();
            }
            copied_until = end + 1;
        }
        index = end + 1;
    }

    result.push_str(&text[copied_until..]);
    result
}

fn cover_description(text: &str) -> bool {
    let lower = lowercase(&trim(text));
    let bytes = lower.as_bytes();
    let word = |byte: u8| byte.is_ascii_alphanumeric() || byte == b'_';

    for offset in 0..bytes.len() {
        if offset > 0 && word(bytes[offset - 1]) {
            continue;
        }
        let mut end = if bytes[offset..].starts_with(b"cover") {
            offset + 5
        } else if bytes[offset..].starts_with(b"rendition") {
            offset + 9
        } else {
            continue;
        };
        if end == bytes.len() {
            return true;
        }
        if !space(bytes[end]) {
            continue;
        }
        while end < bytes.len() && space(bytes[end]) {
            end += 1;
        }
        if end == bytes.len() {
            return true;
        }
        let rest = &lower[end..];
        for prefix in ["ft", "feat", "by"] {
            if !rest.starts_with(prefix) {
                continue;
            }
            let mut length = prefix.len();
            if prefix != "by" && rest.as_bytes().get(length) == Some(&b'.') {
                length += 1;
            }
            if rest.as_bytes().get(length).is_some_and(|byte| space(*byte)) {
                return true;
            }
        }
    }
    false
}

fn split_dashes(text: &str) -> Vec<String> {
    let bytes = text.as_bytes();
    let mut parts = Vec::new();
    let mut start = 0;
    let mut index = 1;

    while index < bytes.len() {
        let length = if bytes[index] == b'-' {
            1
        } else if bytes[index..].starts_with("–".as_bytes())
            || bytes[index..].starts_with("—".as_bytes())
        {
            3
        } else {
            0
        };
        if length == 0
            || !space(bytes[index - 1])
            || index + length >= bytes.len()
            || !space(bytes[index + length])
        {
            index += 1;
            continue;
        }
        parts.push(trim(&text[start..index]));
        index += length;
        while index < bytes.len() && space(bytes[index]) {
            index += 1;
        }
        start = index;
    }
    parts.push(trim(&text[start..]));
    parts
}

fn strip_subtitle(text: &str) -> String {
    let result = trim(text);
    let bytes = result.as_bytes();
    if bytes.is_empty() || !matches!(bytes.last(), Some(b')' | b']')) {
        return result;
    }
    let previous_close = bytes[..bytes.len() - 1]
        .iter()
        .rposition(|byte| *byte == b')' || *byte == b']');
    let search_from = previous_close.map_or(0, |position| position + 1);
    let start = bytes[search_from..]
        .iter()
        .position(|byte| *byte == b'(' || *byte == b'[')
        .map(|position| search_from + position);
    start.map_or(result.clone(), |position| trim(&result[..position]))
}

fn artist_keys(artist: &str) -> BTreeSet<String> {
    let bytes = artist.as_bytes();
    let mut without_owner = artist;
    let mut index = 1;
    while index < bytes.len() {
        let length = if bytes[index] == b'\'' {
            1
        } else if bytes[index..].starts_with("’".as_bytes()) {
            3
        } else {
            0
        };
        if length == 0 || index + length + 1 >= bytes.len() {
            index += 1;
            continue;
        }
        let s = bytes[index + length];
        if (s != b's' && s != b'S') || !space(bytes[index + length + 1]) {
            index += 1;
            continue;
        }
        let mut start = index + length + 1;
        while start < bytes.len() && space(bytes[start]) {
            start += 1;
        }
        without_owner = &artist[start..];
        break;
    }

    let mut keys = BTreeSet::from([normalized(artist), normalized(without_owner)]);
    keys.remove("");
    keys
}

fn title_matches(record: &str, title: &str) -> bool {
    normalized(record) == normalized(title)
        || normalized(&strip_subtitle(record)) == normalized(title)
}

fn split_lines(text: &str) -> Vec<String> {
    let bytes = text.as_bytes();
    let mut lines = Vec::new();
    let mut start = 0;
    let mut index = 0;
    while index < bytes.len() {
        if bytes[index] == b'\r' || bytes[index] == b'\n' {
            lines.push(text[start..index].to_owned());
            if bytes[index] == b'\r' && bytes.get(index + 1) == Some(&b'\n') {
                index += 1;
            }
            start = index + 1;
        }
        index += 1;
    }
    if start < bytes.len() {
        lines.push(text[start..].to_owned());
    }
    lines
}

fn time_tag(raw: &str, start: usize) -> Option<(usize, f64)> {
    let bytes = raw.as_bytes();
    if bytes.get(start) != Some(&b'[') {
        return None;
    }
    let mut cursor = start + 1;
    let minutes_start = cursor;
    while cursor < bytes.len() && bytes[cursor].is_ascii_digit() && cursor - minutes_start < 2 {
        cursor += 1;
    }
    let minutes_digits = cursor - minutes_start;
    if minutes_digits == 0 || bytes.get(cursor) != Some(&b':') {
        return None;
    }
    let minutes = raw[minutes_start..cursor].parse::<u32>().ok()?;
    cursor += 1;

    let seconds_start = cursor;
    for _ in 0..2 {
        if !bytes.get(cursor).is_some_and(u8::is_ascii_digit) {
            return None;
        }
        cursor += 1;
    }
    let seconds = raw[seconds_start..cursor].parse::<u32>().ok()?;
    let mut timestamp = (minutes * 60 + seconds) as f64;

    if bytes.get(cursor) == Some(&b'.') {
        cursor += 1;
        let fraction_start = cursor;
        while cursor < bytes.len() && bytes[cursor].is_ascii_digit() && cursor - fraction_start < 3
        {
            cursor += 1;
        }
        let digits = cursor - fraction_start;
        if digits == 0 || bytes.get(cursor) != Some(&b']') {
            return None;
        }
        let fraction = raw[fraction_start..cursor].parse::<u32>().ok()?;
        let divisor = match digits {
            1 => 10.0,
            2 => 100.0,
            _ => 1000.0,
        };
        timestamp += fraction as f64 / divisor;
    } else if bytes.get(cursor) != Some(&b']') {
        return None;
    }

    Some((cursor + 1, timestamp))
}

pub fn parse_lrc(text: &str) -> Vec<TimedLine> {
    if text.len() > MAXIMUM_JSON_SIZE {
        return Vec::new();
    }
    const MAXIMUM_LINES: usize = 100_000;
    const MAXIMUM_LINE_TAGS: usize = 1024;
    const MAXIMUM_EXPANDED_BYTES: usize = 16 * 1024 * 1024;

    let mut lines = Vec::new();
    let mut expanded_bytes = 0_usize;
    for raw in split_lines(text) {
        let bytes = raw.as_bytes();
        let mut lyric = String::new();
        let mut start = 0;
        let mut scan = 0;
        let mut timestamps = Vec::new();

        while scan < bytes.len() {
            let Some(relative_open) = bytes[scan..].iter().position(|byte| *byte == b'[') else {
                break;
            };
            let position = scan + relative_open;
            if let Some((end, timestamp)) = time_tag(&raw, position) {
                if timestamps.len() >= MAXIMUM_LINE_TAGS {
                    return Vec::new();
                }
                lyric.push_str(&raw[start..position]);
                start = end;
                scan = end;
                timestamps.push(timestamp);
            } else {
                scan = position + 1;
            }
        }
        if timestamps.is_empty() {
            continue;
        }
        lyric.push_str(&raw[start..]);
        let lyric = trim(&lyric);
        if lines.len() + timestamps.len() > MAXIMUM_LINES {
            return Vec::new();
        }
        let expansion = timestamps.len().saturating_mul(lyric.len());
        if expansion > MAXIMUM_EXPANDED_BYTES - expanded_bytes {
            return Vec::new();
        }
        expanded_bytes += expansion;
        for timestamp in timestamps {
            lines.push(TimedLine::new(timestamp, lyric.clone()));
        }
    }
    lines.sort_by(|left, right| left.timestamp.total_cmp(&right.timestamp));
    lines
}

pub fn active_line(lyrics: &[TimedLine], position: f64) -> i32 {
    let next = lyrics.partition_point(|line| line.timestamp <= position);
    if next == 0 { -1 } else { (next - 1) as i32 }
}

pub fn search_candidates(track: &Track) -> Vec<(String, String)> {
    let cleaned = trim(&strip_video_qualifiers(&track.title));
    let mut derived = Vec::<(String, String)>::new();
    let mut searches = Vec::<(String, String)>::new();
    let mut video_metadata = cleaned != track.title
        || cleaned.contains("//")
        || cover_description(&cleaned)
        || trim(&track.artist).is_empty();

    if let Some(slash) = cleaned.find("//") {
        let artist_hint = trim(&cleaned[..slash]);
        let song_and_channel = trim(&cleaned[slash + 2..]);
        let song = split_dashes(&song_and_channel).remove(0);
        if !song.is_empty() {
            if !artist_hint.is_empty() {
                derived.push((song.clone(), artist_hint));
            }
            derived.push((song, track.artist.clone()));
        }
    } else {
        let parts = split_dashes(&cleaned);
        if parts.len() > 1 {
            let first = parts[0].clone();
            if normalized(&first) == normalized(&track.artist) {
                video_metadata = true;
            }
            if parts.len() == 2 && cover_description(&parts[1]) {
                derived.push((first, track.artist.clone()));
            } else {
                let song = parts[1].clone();
                derived.push((song.clone(), first.clone()));
                derived.push((song, track.artist.clone()));
                if !track.artist.is_empty() && normalized(&first) != normalized(&track.artist) {
                    derived.push((first, track.artist.clone()));
                }
            }
        }
    }
    if derived.is_empty() {
        derived.push((cleaned, track.artist.clone()));
    }
    if !video_metadata {
        searches.push((track.title.clone(), track.artist.clone()));
    }
    for (title, artist) in &derived {
        if artist.is_empty() {
            continue;
        }
        searches.push((title.clone(), artist.clone()));
        let mut spaced = String::with_capacity(artist.len());
        let bytes = artist.as_bytes();
        for (index, character) in artist.char_indices() {
            let before = if index > 0 { bytes[index - 1] } else { 0 };
            if index > 0
                && (before.is_ascii_lowercase() || before.is_ascii_digit())
                && character.is_ascii_uppercase()
            {
                spaced.push(' ');
            }
            spaced.push(character);
        }
        if &spaced != artist {
            searches.push((title.clone(), spaced));
        }
    }
    for (title, _) in &derived {
        searches.push((title.clone(), String::new()));
    }
    searches.push((track.title.clone(), track.artist.clone()));

    let mut unique = Vec::new();
    let mut seen = BTreeSet::new();
    for (title, artist) in searches {
        let candidate = (trim(&title), trim(&artist));
        let key = (folded(&candidate.0, false), folded(&candidate.1, false));
        if !candidate.0.is_empty() && seen.insert(key) {
            unique.push(candidate);
        }
    }
    unique
}

fn url_encode(text: &str) -> String {
    const HEX: &[u8; 16] = b"0123456789ABCDEF";
    let mut encoded = String::with_capacity(text.len());
    for byte in text.bytes() {
        if byte.is_ascii_alphanumeric() || matches!(byte, b'-' | b'.' | b'_' | b'~') {
            encoded.push(byte as char);
        } else if byte == b' ' {
            encoded.push('+');
        } else {
            encoded.push('%');
            encoded.push(HEX[(byte >> 4) as usize] as char);
            encoded.push(HEX[(byte & 15) as usize] as char);
        }
    }
    encoded
}

fn http_get(url: &str, timeout: f64, cancel: Option<&Cancel>) -> HttpResponse {
    let args = vec![
        "curl".to_owned(),
        "--silent".to_owned(),
        "--show-error".to_owned(),
        "--location".to_owned(),
        "--max-time".to_owned(),
        format!("{timeout:.6}"),
        "--user-agent".to_owned(),
        "TerminalLyrics/0.1.0 (https://lrclib.net/docs)".to_owned(),
        "--header".to_owned(),
        "Accept: application/json".to_owned(),
        "--write-out".to_owned(),
        "\n%{http_code}".to_owned(),
        "--".to_owned(),
        url.to_owned(),
    ];
    let result = run_process(&args, timeout + 0.1, cancel);
    if result.cancelled {
        return HttpResponse::default();
    }
    if result.timed_out {
        return HttpResponse::new(0, Vec::new(), "Request timed out");
    }
    if result.exit_code != 0 {
        let error = trim(&String::from_utf8_lossy(&result.error));
        return HttpResponse::new(
            0,
            Vec::new(),
            if error.is_empty() {
                format!("curl failed (exit {})", result.exit_code)
            } else {
                error
            },
        );
    }
    let Some(separator) = result.output.iter().rposition(|byte| *byte == b'\n') else {
        return HttpResponse::new(0, Vec::new(), "Missing HTTP response status");
    };
    let code = &result.output[separator + 1..];
    if code.len() != 3 || !code.iter().all(u8::is_ascii_digit) {
        return HttpResponse::new(0, Vec::new(), "Invalid HTTP response status");
    }
    let status =
        (code[0] - b'0') as i32 * 100 + (code[1] - b'0') as i32 * 10 + (code[2] - b'0') as i32;
    HttpResponse::new(status, result.output[..separator].to_vec(), "")
}

fn wait_retry(delay: f64, cancel: Option<&Cancel>) -> bool {
    let stop = monotonic_seconds() + delay;
    while !cancelled(cancel) {
        let remaining = stop - monotonic_seconds();
        if remaining <= 0.0 {
            return true;
        }
        thread::sleep(Duration::from_secs_f64(remaining.min(0.025)));
    }
    false
}

struct CancelReader<'a> {
    body: &'a [u8],
    offset: usize,
    cancel: Option<&'a Cancel>,
}

impl Read for CancelReader<'_> {
    fn read(&mut self, buffer: &mut [u8]) -> io::Result<usize> {
        if cancelled(self.cancel) {
            return Err(io::Error::new(
                io::ErrorKind::Interrupted,
                "Lyrics search cancelled",
            ));
        }
        let count = buffer
            .len()
            .min(4096)
            .min(self.body.len().saturating_sub(self.offset));
        buffer[..count].copy_from_slice(&self.body[self.offset..self.offset + count]);
        self.offset += count;
        Ok(count)
    }
}

fn validate_json(
    value: &Value,
    depth: usize,
    nodes: &mut usize,
    cancel: Option<&Cancel>,
) -> Result<(), String> {
    if depth > MAXIMUM_JSON_DEPTH || *nodes >= MAXIMUM_JSON_NODES {
        return Err("JSON response exceeds complexity limit".to_owned());
    }
    *nodes += 1;
    if (*nodes).is_multiple_of(256) && cancelled(cancel) {
        return Err("Lyrics search cancelled".to_owned());
    }
    match value {
        Value::Array(items) => {
            for item in items {
                validate_json(item, depth + 1, nodes, cancel)?;
            }
        }
        Value::Object(members) => {
            for item in members.values() {
                validate_json(item, depth + 1, nodes, cancel)?;
            }
        }
        _ => {}
    }
    Ok(())
}

fn parse_json(body: &[u8], cancel: Option<&Cancel>) -> Result<Value, String> {
    if body.len() > MAXIMUM_JSON_SIZE {
        return Err("Lyrics response exceeds size limit".to_owned());
    }
    let reader = CancelReader {
        body,
        offset: 0,
        cancel,
    };
    let value: Value = serde_json::from_reader(reader).map_err(|error| {
        if cancelled(cancel) {
            "Lyrics search cancelled".to_owned()
        } else if error.to_string().contains("recursion limit") {
            "JSON response exceeds complexity limit".to_owned()
        } else {
            format!("Invalid JSON response at byte {}", error.column())
        }
    })?;
    let mut nodes = 0;
    validate_json(&value, 0, &mut nodes, cancel)?;
    Ok(value)
}

fn json_kind(value: &Value) -> u8 {
    match value {
        Value::Null => 0,
        Value::Bool(_) => 1,
        Value::Number(_) => 2,
        Value::String(_) => 3,
        Value::Array(_) => 4,
        Value::Object(_) => 5,
    }
}

fn scalar_text(value: &Value) -> String {
    match value {
        Value::Bool(value) => value.to_string(),
        Value::Number(value) => value.to_string(),
        Value::String(value) => value.clone(),
        _ => String::new(),
    }
}

fn identity(json: &Value) -> String {
    // Length prefixes make this a canonical, unambiguous internal identity.
    let value = scalar_text(json);
    let mut result = format!("{}:{}:{value}", json_kind(json), value.len());
    if let Value::Array(items) = json {
        for item in items {
            let part = identity(item);
            result.push_str(&format!("{}:{part}", part.len()));
        }
    }
    if let Value::Object(members) = json {
        let mut keys: Vec<_> = members.keys().collect();
        keys.sort();
        for key in keys {
            let part = identity(&members[key]);
            result.push_str(&format!("{}:{key}", key.len()));
            result.push_str(&format!("{}:{part}", part.len()));
        }
    }
    result
}

struct Record {
    json: Value,
    artist_matches: bool,
    usable: bool,
}

impl Record {
    fn string(&self, name: &str) -> &str {
        self.json.get(name).and_then(Value::as_str).unwrap_or("")
    }

    fn title(&self) -> &str {
        self.string("trackName")
    }

    fn synced(&self) -> &str {
        self.string("syncedLyrics")
    }

    fn plain(&self) -> &str {
        self.string("plainLyrics")
    }

    fn readable(&self) -> bool {
        !trim(self.plain()).is_empty() || !parse_lrc(self.synced()).is_empty()
    }
}

fn duration_difference(record: &Record, track: &Track) -> f64 {
    if !track.duration.is_finite() || track.duration <= 0.0 {
        return -1.0;
    }
    let Some(value) = record.json.get("duration") else {
        return -1.0;
    };
    if !matches!(value, Value::Number(_) | Value::String(_)) {
        return -1.0;
    }
    let text = trim(&scalar_text(value));
    let Ok(duration) = text.parse::<f64>() else {
        return -1.0;
    };
    if !duration.is_finite() || duration <= 0.0 {
        return -1.0;
    }
    (duration - track.duration).abs()
}

fn timing_compatible(record: &Record, track: &Track) -> bool {
    duration_difference(record, track) <= 2.0
}

fn has_lyrics(records: &[Record]) -> bool {
    records.iter().any(|record| record.usable)
}

fn fetch_lyrics_inner(track: &Track, cancel: Option<&Cancel>, get: &HttpGet<'_>) -> LyricsResult {
    let deadline = monotonic_seconds() + SEARCH_TIMEOUT;
    let searches = search_candidates(track);
    let mut known_artists = Vec::new();
    for (title, artist) in &searches {
        if !artist.is_empty() {
            known_artists.push((title.clone(), artist_keys(artist)));
        }
    }
    let mut records = Vec::<Record>::new();
    let mut identities = HashMap::<String, usize>::new();
    let mut error = String::new();

    'searches: for (title, artist) in &searches {
        if cancelled(cancel) {
            return LyricsResult::default();
        }
        if monotonic_seconds() >= deadline {
            error = SEARCH_TIMEOUT_MESSAGE.to_owned();
            break;
        }
        let mut url = format!(
            "https://lrclib.net/api/search?track_name={}",
            url_encode(title)
        );
        if !artist.is_empty() {
            url.push_str("&artist_name=");
            url.push_str(&url_encode(artist));
        }
        if !track.album.is_empty() && title == &track.title && artist == &track.artist {
            url.push_str("&album_name=");
            url.push_str(&url_encode(&track.album));
        }

        let mut results = Value::Null;
        for attempt in 0..3 {
            if cancelled(cancel) {
                return LyricsResult::default();
            }
            let mut remaining = deadline - monotonic_seconds();
            if remaining <= 0.0 {
                error = SEARCH_TIMEOUT_MESSAGE.to_owned();
                break;
            }
            let mut retry = false;
            let response = get(&url, REQUEST_TIMEOUT.min(remaining), cancel);
            if cancelled(cancel) {
                return LyricsResult::default();
            }
            if !response.error.is_empty() || response.status == 0 {
                error = format!(
                    "Could not reach the lyrics service: {}",
                    if response.error.is_empty() {
                        "No HTTP response".to_owned()
                    } else {
                        response.error
                    }
                );
                retry = true;
            } else if response.status == 404 {
                results = Value::Array(Vec::new());
                error.clear();
                break;
            } else if response.status == 429 {
                error = "Lyrics service is rate limiting requests. Please wait a little and retry."
                    .to_owned();
            } else if !(200..300).contains(&response.status) {
                error = format!("Lyrics service returned HTTP {}.", response.status);
                retry = matches!(response.status, 500 | 502 | 503 | 504);
            } else {
                match parse_json(&response.body, cancel) {
                    Ok(value) => {
                        results = value;
                        error.clear();
                        break;
                    }
                    Err(message) => {
                        error = format!("Could not read the lyrics service response: {message}");
                    }
                }
            }
            if cancelled(cancel) {
                return LyricsResult::default();
            }
            if !retry || attempt == 2 || has_lyrics(&records) {
                break;
            }
            remaining = deadline - monotonic_seconds();
            if remaining <= 0.0 {
                error = SEARCH_TIMEOUT_MESSAGE.to_owned();
                break;
            }
            if !wait_retry((0.5 * (1_u32 << attempt) as f64).min(remaining), cancel) {
                return LyricsResult::default();
            }
            error.clear();
        }
        if cancelled(cancel) {
            return LyricsResult::default();
        }
        if !error.is_empty() {
            break;
        }
        let Value::Array(items) = results else {
            continue;
        };

        for json in items {
            if cancelled(cancel) {
                return LyricsResult::default();
            }
            if !json.is_object() {
                continue;
            }
            let record_title = json.get("trackName").and_then(Value::as_str).unwrap_or("");
            if !title_matches(record_title, title) {
                continue;
            }
            let record_artist = json.get("artistName").and_then(Value::as_str).unwrap_or("");
            let keys = artist_keys(record_artist);
            let mut matches = false;
            for (known_title, known_keys) in &known_artists {
                if !title_matches(record_title, known_title) {
                    continue;
                }
                if keys.intersection(known_keys).next().is_some() {
                    matches = true;
                    break;
                }
            }
            let key = match json.get("id") {
                Some(id @ (Value::String(_) | Value::Number(_) | Value::Bool(_))) => {
                    format!("id:{}", scalar_text(id))
                }
                _ => format!("record:{}", identity(&json)),
            };
            let mut record = Record {
                json,
                artist_matches: matches,
                usable: false,
            };
            record.usable = record.readable();
            if let Some(index) = identities.get(&key).copied() {
                records[index] = record;
            } else {
                identities.insert(key, records.len());
                records.push(record);
            }
        }

        let exact = records.iter().any(|record| {
            record.artist_matches
                && normalized(record.title()) == normalized(title)
                && record.usable
                && timing_compatible(record, track)
        });
        if exact {
            break 'searches;
        }
        if artist.is_empty()
            && has_lyrics(&records)
            && records
                .iter()
                .any(|record| timing_compatible(record, track) && record.usable)
        {
            break 'searches;
        }
    }

    if !error.is_empty() && !has_lyrics(&records) {
        return LyricsResult {
            message: error,
            ..LyricsResult::default()
        };
    }
    if records.is_empty() {
        return LyricsResult {
            message: "Lyrics were not found.".to_owned(),
            ..LyricsResult::default()
        };
    }

    let exact_title = |record: &Record| {
        searches
            .iter()
            .any(|(title, _)| normalized(record.title()) == normalized(title))
    };
    let rank = |record: &Record| {
        let difference = duration_difference(record, track);
        let duration = (
            if difference < 0.0 {
                0
            } else if difference <= 2.0 {
                1
            } else {
                -1
            },
            (0.0..=2.0).contains(&difference) && !record.synced().is_empty(),
            if difference < 0.0 { 0.0 } else { -difference },
        );
        (
            record.usable,
            (if exact_title(record) { 2 } else { 0 }) + if record.artist_matches { 4 } else { 0 },
            duration,
            !track.album.is_empty()
                && folded(record.string("albumName"), false) == folded(&track.album, false),
            !record.synced().is_empty(),
        )
    };

    // Keep the first record when ranks are equal, like std::max_element.
    let mut best = 0;
    for index in 1..records.len() {
        if rank(&records[index]) > rank(&records[best]) {
            best = index;
        }
    }
    let best = &records[best];
    let synced = parse_lrc(best.synced());
    let mut plain = split_lines(&trim(best.plain()));
    if !synced.is_empty()
        && best.artist_matches
        && exact_title(best)
        && timing_compatible(best, track)
    {
        return LyricsResult {
            synced,
            ..LyricsResult::default()
        };
    }
    if !synced.is_empty() && plain.is_empty() {
        let mut text = String::new();
        for line in synced {
            if !text.is_empty() {
                text.push('\n');
            }
            text.push_str(&line.text);
        }
        plain = split_lines(&trim(&text));
    }
    if !plain.is_empty() {
        return LyricsResult {
            plain,
            ..LyricsResult::default()
        };
    }
    LyricsResult {
        message: "This match does not include readable lyrics.".to_owned(),
        ..LyricsResult::default()
    }
}

pub fn fetch_lyrics(track: &Track, cancel: Option<&Cancel>) -> LyricsResult {
    fetch_lyrics_inner(track, cancel, &http_get)
}

pub fn fetch_lyrics_with(
    track: &Track,
    cancel: Option<&Cancel>,
    get: &HttpGet<'_>,
) -> LyricsResult {
    fetch_lyrics_inner(track, cancel, get)
}
