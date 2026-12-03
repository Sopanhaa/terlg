use crate::lyrics_loader::LyricsLoader;
use crate::lyrics_service::active_line;
use crate::models::{LyricsResult, Track, monotonic_seconds};
use crate::playback_clock::PlaybackClock;
use crate::player::{current_track, run_playerctl};
use nix::errno::Errno;
use nix::poll::{PollFd, PollFlags, PollTimeout, poll};
use nix::sys::termios::{
    ControlFlags, InputFlags, LocalFlags, OutputFlags, SetArg, SpecialCharacterIndices, Termios,
    tcgetattr, tcsetattr,
};
use signal_hook::consts::signal::{SIGHUP, SIGINT, SIGQUIT, SIGTERM, SIGWINCH};
use signal_hook::iterator::Signals;
use std::env;
use std::ffi::OsStr;
use std::io::{self, IsTerminal, Write};
use std::os::fd::AsFd;
use terminal_size::{Height, Width, terminal_size};
use unicode_width::UnicodeWidthChar;

#[derive(Clone, Debug, PartialEq)]
pub struct Options {
    pub player: String,
    pub refresh: f64,
    pub offset: f64,
}

impl Default for Options {
    fn default() -> Self {
        Self {
            player: String::new(),
            refresh: 0.5,
            offset: 0.0,
        }
    }
}

#[derive(Clone, Copy, Debug, Eq, Hash, PartialEq)]
pub enum Key {
    Char(char),
    Up,
    Down,
    Left,
    Right,
    PageUp,
    PageDown,
    Home,
    End,
    BackTab,
    Escape,
}

#[derive(Clone, Debug)]
struct Glyph {
    text: String,
    code: char,
    width: i32,
}

fn wide_character(code: char) -> bool {
    let code = code as u32;
    code >= 0x1100
        && (code <= 0x115f
            || code == 0x2329
            || code == 0x232a
            || (0x2e80..=0xa4cf).contains(&code) && code != 0x303f
            || (0xac00..=0xd7a3).contains(&code)
            || (0xf900..=0xfaff).contains(&code)
            || (0xfe10..=0xfe19).contains(&code)
            || (0xfe30..=0xfe6f).contains(&code)
            || (0xff00..=0xff60).contains(&code)
            || (0xffe0..=0xffe6).contains(&code)
            || (0x1f300..=0x1faff).contains(&code)
            || (0x20000..=0x3fffd).contains(&code))
}

fn character_width(code: char) -> i32 {
    if let Some(width) = UnicodeWidthChar::width(code) {
        return width as i32;
    }
    let value = code as u32;
    if (0x0300..=0x036f).contains(&value)
        || (0x1ab0..=0x1aff).contains(&value)
        || (0x1dc0..=0x1dff).contains(&value)
        || (0x20d0..=0x20ff).contains(&value)
        || (0xfe00..=0xfe0f).contains(&value)
        || (0xfe20..=0xfe2f).contains(&value)
        || (0xe0100..=0xe01ef).contains(&value)
    {
        0
    } else if wide_character(code) {
        2
    } else {
        1
    }
}

fn is_control(code: char) -> bool {
    let value = code as u32;
    value < 0x20
        || (0x7f..=0x9f).contains(&value)
        || value == 0x00ad
        || value == 0x061c
        || value == 0x180e
        || (0x200b..=0x200f).contains(&value)
        || (0x2028..=0x202e).contains(&value)
        || (0x2060..=0x206f).contains(&value)
        || value == 0xfeff
        || (0xfff9..=0xfffb).contains(&value)
        || (0xe0000..=0xe007f).contains(&value)
}

fn glyphs(text: &[u8]) -> Vec<Glyph> {
    let mut output = Vec::new();
    let mut column = 0usize;
    let mut i = 0usize;
    while i < text.len() {
        let begin = i;
        let first = text[i];
        i += 1;
        let mut code = first as u32;
        let mut extra = 0usize;
        if (0xc2..=0xdf).contains(&first) {
            code &= 0x1f;
            extra = 1;
        } else if (0xe0..=0xef).contains(&first) {
            code &= 0x0f;
            extra = 2;
        } else if (0xf0..=0xf4).contains(&first) {
            code &= 0x07;
            extra = 3;
        } else if first >= 0x80 {
            code = 0xfffd;
        }
        let mut valid = code != 0xfffd;
        if extra != 0 {
            if i + extra > text.len() {
                valid = false;
            } else {
                for j in 0..extra {
                    let byte = text[i + j];
                    if byte & 0xc0 != 0x80 {
                        valid = false;
                        break;
                    }
                    code = (code << 6) | (byte & 0x3f) as u32;
                }
                if valid
                    && (extra == 1 && code < 0x80
                        || extra == 2 && code < 0x800
                        || extra == 3 && code < 0x10000
                        || code > 0x10ffff
                        || (0xd800..=0xdfff).contains(&code))
                {
                    valid = false;
                }
                if valid {
                    i += extra;
                }
            }
        }
        if !valid {
            output.push(Glyph {
                text: "\u{fffd}".to_owned(),
                code: '\u{fffd}',
                width: 1,
            });
            column += 1;
            continue;
        }

        let code = char::from_u32(code).expect("validated UTF-8 scalar");
        if code == '\t' {
            let spaces = 4 - column % 4;
            for _ in 0..spaces {
                output.push(Glyph {
                    text: " ".to_owned(),
                    code: ' ',
                    width: 1,
                });
            }
            column += spaces;
            continue;
        }

        if is_control(code) {
            output.push(Glyph {
                text: " ".to_owned(),
                code: ' ',
                width: 1,
            });
        } else {
            let glyph = std::str::from_utf8(&text[begin..i])
                .expect("validated UTF-8")
                .to_owned();
            output.push(Glyph {
                text: glyph,
                code,
                width: character_width(code),
            });
        }
        column = if code == '\n' || code == '\r' {
            0
        } else {
            column + 1
        };
    }
    output
}

fn width_of(text: &[Glyph], begin: usize, end: usize) -> i32 {
    text[begin..end].iter().map(|glyph| glyph.width).sum()
}

fn join(text: &[Glyph], begin: usize, end: usize) -> String {
    let mut output = String::new();
    for glyph in &text[begin..end] {
        output.push_str(&glyph.text);
    }
    output
}

pub fn display_width(text: impl AsRef<[u8]>) -> usize {
    let clean = glyphs(text.as_ref());
    width_of(&clean, 0, clean.len()) as usize
}

pub fn clip_text(text: impl AsRef<[u8]>, width: i32, ellipsis: bool) -> String {
    if width < 1 {
        return String::new();
    }
    let clean = glyphs(text.as_ref());
    if width_of(&clean, 0, clean.len()) <= width {
        return join(&clean, 0, clean.len());
    }
    let available = width - i32::from(ellipsis);
    let mut used = 0;
    let mut end = 0;
    while end < clean.len() && used + clean[end].width <= available {
        used += clean[end].width;
        end += 1;
    }
    let mut output = join(&clean, 0, end);
    if ellipsis {
        output.push('…');
    }
    output
}

pub fn wrap_text(text: impl AsRef<[u8]>, width: i32) -> Vec<String> {
    if width < 1 {
        return vec![String::new()];
    }
    let clean = glyphs(text.as_ref());
    let mut begin = 0usize;
    let mut end = clean.len();
    while begin < end && clean[begin].code == ' ' {
        begin += 1;
    }
    while end > begin && clean[end - 1].code == ' ' {
        end -= 1;
    }
    if begin == end {
        return vec![String::new()];
    }

    let mut lines = Vec::new();
    while begin < end {
        let mut stop = begin;
        let mut space = begin;
        let mut used = 0;
        while stop < end && used + clean[stop].width <= width {
            if clean[stop].code == ' ' {
                space = stop;
            }
            used += clean[stop].width;
            stop += 1;
        }
        if stop == end {
            lines.push(join(&clean, begin, end));
            break;
        }
        if space > begin {
            stop = space;
        }
        if stop == begin {
            lines.push("?".to_owned());
            begin += 1;
        } else {
            lines.push(join(&clean, begin, stop));
            begin = stop;
        }
        while begin < end && clean[begin].code == ' ' {
            begin += 1;
        }
    }
    lines
}

pub fn playback_command(key: Key) -> Option<&'static str> {
    match key {
        Key::Char(' ') => Some("play-pause"),
        Key::Char('n' | 'N') => Some("next"),
        Key::Char('b' | 'B') => Some("previous"),
        _ => None,
    }
}

fn write_terminal(text: &str) -> Result<(), String> {
    let stdout = io::stdout();
    let mut output = stdout.lock();
    output
        .write_all(text.as_bytes())
        .and_then(|()| output.flush())
        .map_err(|_| "Cannot write to the terminal.".to_owned())
}

struct Terminal {
    original: Termios,
    active: bool,
    color: bool,
    colors256: bool,
}

impl Terminal {
    fn new() -> Result<Self, String> {
        let stdin = io::stdin();
        if !stdin.is_terminal() || !io::stdout().is_terminal() {
            return Err("Live view requires an interactive terminal.".to_owned());
        }
        let original =
            tcgetattr(&stdin).map_err(|_| "Cannot read terminal settings.".to_owned())?;
        let mut raw = original.clone();
        raw.input_flags.remove(
            InputFlags::BRKINT
                | InputFlags::ICRNL
                | InputFlags::INPCK
                | InputFlags::ISTRIP
                | InputFlags::IXON,
        );
        raw.output_flags.remove(OutputFlags::OPOST);
        raw.control_flags.insert(ControlFlags::CS8);
        raw.local_flags
            .remove(LocalFlags::ECHO | LocalFlags::ICANON | LocalFlags::IEXTEN);
        raw.control_chars[SpecialCharacterIndices::VMIN as usize] = 0;
        raw.control_chars[SpecialCharacterIndices::VTIME as usize] = 0;
        tcsetattr(&stdin, SetArg::TCSANOW, &raw)
            .map_err(|_| "Cannot set terminal input mode.".to_owned())?;

        let term = env::var_os("TERM");
        let color = env::var_os("NO_COLOR").is_none()
            && term
                .as_ref()
                .is_some_and(|value| value.as_os_str() != OsStr::new("dumb"));
        let colors256 = color
            && (term
                .as_ref()
                .is_some_and(|value| value.to_string_lossy().contains("256color"))
                || env::var_os("COLORTERM").is_some());
        let mut terminal = Self {
            original,
            active: true,
            color,
            colors256,
        };
        if let Err(error) = write_terminal("\x1b[?1049h\x1b[?25l") {
            terminal.restore();
            return Err(error);
        }
        Ok(terminal)
    }

    fn dimensions(&self) -> (i32, i32) {
        match terminal_size() {
            Some((Width(width), Height(height))) if width != 0 && height != 0 => {
                (height as i32, width as i32)
            }
            _ => (24, 80),
        }
    }

    fn restore(&mut self) {
        if !self.active {
            return;
        }
        {
            let stdout = io::stdout();
            let mut output = stdout.lock();
            let _ = output.write_all(b"\x1b[0m\x1b[?25h\x1b[?1049l");
            let _ = output.flush();
        }
        let stdin = io::stdin();
        while let Err(Errno::EINTR) = tcsetattr(&stdin, SetArg::TCSANOW, &self.original) {}
        self.active = false;
    }
}

impl Drop for Terminal {
    fn drop(&mut self) {
        self.restore();
    }
}

#[derive(Default)]
struct Keyboard {
    pending: Vec<u8>,
    hangup: bool,
}

impl Keyboard {
    fn next(&mut self, timeout_ms: u16) -> Result<Option<Key>, String> {
        if self.pending.is_empty() {
            self.read_input(timeout_ms)?;
        }
        if self.pending.is_empty() {
            return Ok(None);
        }
        if self.pending[0] != 0x1b {
            return Ok(Some(Key::Char(self.pending.remove(0) as char)));
        }
        if self.pending.len() == 1
            || (self.pending[1] == b'[' || self.pending[1] == b'O') && self.pending.len() < 3
        {
            self.read_input(15)?;
        }
        if self.pending.len() == 1 {
            self.pending.remove(0);
            return Ok(Some(Key::Escape));
        }
        if self.pending[1] != b'[' && self.pending[1] != b'O' {
            self.pending.remove(0);
            return Ok(Some(Key::Escape));
        }
        let mut end = 2usize;
        while end < self.pending.len() && !(b'@'..=b'~').contains(&self.pending[end]) {
            end += 1;
        }
        if end == self.pending.len() {
            self.read_input(15)?;
            while end < self.pending.len() && !(b'@'..=b'~').contains(&self.pending[end]) {
                end += 1;
            }
        }
        if end == self.pending.len() {
            self.pending.clear();
            return Ok(None);
        }
        let sequence = self.pending[..=end].to_vec();
        self.pending.drain(..=end);
        let key = match sequence[sequence.len() - 1] {
            b'A' => Some(Key::Up),
            b'B' => Some(Key::Down),
            b'C' => Some(Key::Right),
            b'D' => Some(Key::Left),
            b'H' => Some(Key::Home),
            b'F' => Some(Key::End),
            b'Z' => Some(Key::BackTab),
            b'~' => {
                let number = &sequence[2..sequence.len() - 1];
                let number = number
                    .split(|byte| *byte == b';')
                    .next()
                    .unwrap_or_default();
                match number {
                    b"1" | b"7" => Some(Key::Home),
                    b"4" | b"8" => Some(Key::End),
                    b"5" => Some(Key::PageUp),
                    b"6" => Some(Key::PageDown),
                    _ => None,
                }
            }
            _ => None,
        };
        Ok(key)
    }

    fn read_input(&mut self, timeout_ms: u16) -> Result<(), String> {
        let stdin = io::stdin();
        let mut input = [PollFd::new(stdin.as_fd(), PollFlags::POLLIN)];
        let result = match poll(&mut input, PollTimeout::from(timeout_ms)) {
            Ok(result) => result,
            Err(Errno::EINTR) => return Ok(()),
            Err(_) => return Err("Cannot poll terminal input.".to_owned()),
        };
        let events = input[0].revents().unwrap_or_else(PollFlags::empty);
        if result > 0
            && events.intersects(PollFlags::POLLHUP | PollFlags::POLLERR | PollFlags::POLLNVAL)
        {
            self.hangup = true;
            return Ok(());
        }
        if result > 0 && events.contains(PollFlags::POLLIN) {
            let mut bytes = [0u8; 128];
            match nix::unistd::read(&stdin, &mut bytes) {
                Ok(count) if count > 0 => self.pending.extend_from_slice(&bytes[..count]),
                Ok(_) => {}
                Err(Errno::EINTR | Errno::EAGAIN) => {}
                Err(_) => return Err("Cannot read terminal input.".to_owned()),
            }
        }
        Ok(())
    }
}

#[derive(Clone, Copy)]
enum Style {
    Text,
    Muted,
    Artist,
    ArtistEnd,
    Pill,
    Selected,
    Current,
    Rule,
}

struct Canvas<'a> {
    terminal: &'a Terminal,
    height: i32,
    width: i32,
    output: String,
}

impl<'a> Canvas<'a> {
    fn new(terminal: &'a Terminal) -> Self {
        let (height, width) = terminal.dimensions();
        let output = Self::style_for(terminal, Style::Text) + "\x1b[2J\x1b[H";
        Self {
            terminal,
            height,
            width,
            output,
        }
    }

    fn put(&mut self, row: i32, column: i32, text: &str, kind: Style, bold: bool) {
        let available = self.width - column - i32::from(row == self.height - 1);
        if row < 0 || row >= self.height || column < 0 || column >= self.width || available < 1 {
            return;
        }
        self.output
            .push_str(&format!("\x1b[{};{}H", row + 1, column + 1));
        self.output.push_str(&self.style(kind));
        if bold {
            self.output.push_str("\x1b[1m");
        }
        self.output.push_str(&clip_text(text, available, false));
    }

    fn finish(mut self) -> Result<(), String> {
        self.output.push_str("\x1b[0m");
        write_terminal(&self.output)
    }

    fn style(&self, kind: Style) -> String {
        Self::style_for(self.terminal, kind)
    }

    fn style_for(terminal: &Terminal, kind: Style) -> String {
        let mut result = "\x1b[0m".to_owned();
        if !terminal.color {
            if matches!(kind, Style::Selected | Style::Current) {
                result.push_str("\x1b[7m");
            }
            return result;
        }
        if terminal.colors256 {
            let foreground = match kind {
                Style::Text => 255,
                Style::Muted => 245,
                Style::Artist => 140,
                Style::ArtistEnd => 175,
                Style::Pill => 252,
                Style::Selected | Style::Current => 255,
                Style::Rule => 241,
            };
            let background = match kind {
                Style::Pill => 239,
                Style::Current => 242,
                _ => 235,
            };
            result.push_str(&format!("\x1b[38;5;{foreground}m\x1b[48;5;{background}m"));
            return result;
        }
        if matches!(kind, Style::Current | Style::Selected) {
            result.push_str("\x1b[30;47m");
        } else if matches!(kind, Style::Artist | Style::ArtistEnd) {
            result.push_str("\x1b[35;40m");
        } else {
            result.push_str("\x1b[37;40m");
        }
        result
    }
}

fn time_label(position: Option<f64>) -> String {
    let Some(position) = position.filter(|value| value.is_finite() && *value >= 0.0) else {
        return "--:--".to_owned();
    };
    let minutes = (position / 60.0).floor();
    let seconds = (position % 60.0) as i32;
    format!("{minutes:02.0}:{seconds:02}")
}

#[allow(clippy::too_many_arguments)]
fn draw(
    terminal: &Terminal,
    track: &Track,
    lyrics: &LyricsResult,
    position: Option<f64>,
    status: &str,
    message: &str,
    overview: bool,
    scroll: i32,
    notice: &str,
    offset: f64,
) -> Result<(i32, i32), String> {
    let mut canvas = Canvas::new(terminal);
    let position = position.filter(|value| value.is_finite() && *value >= 0.0);
    if canvas.height < 8 || canvas.width < 30 {
        canvas.put(
            0,
            0,
            "Please make the terminal larger (at least 30x8).",
            Style::Text,
            false,
        );
        canvas.finish()?;
        return Ok((0, 0));
    }
    let padding = if canvas.width >= 70 { 4 } else { 2 };
    let width = 100.min(canvas.width - padding * 2);
    let left = (canvas.width - width) / 2;
    let compact = canvas.height < 18;
    let top = if compact { 0 } else { 1 };
    let title = wrap_text(&track.title, width);
    let title_limit = if canvas.height >= 24 { 2 } else { 1 };
    let title_count = title.len().min(title_limit as usize) as i32;
    for i in 0..title_count {
        let mut line = title[i as usize].clone();
        if i == title_limit - 1 && title.len() > title_limit as usize {
            line = clip_text(line + " …", width, true);
        }
        canvas.put(top + i, left, &line, Style::Text, true);
    }
    let artist_row = top + title_count + i32::from(canvas.height >= 24);
    let artist = clip_text(
        format!(
            "Song by {}",
            if track.artist.is_empty() {
                "Unknown artist"
            } else {
                &track.artist
            }
        ),
        width,
        true,
    );
    let artist_glyphs = glyphs(artist.as_bytes());
    let mut split = 0usize;
    let artist_half = 8.max(display_width(&artist) as i32 / 2);
    let mut used = 0;
    for (i, glyph) in artist_glyphs.iter().enumerate() {
        if used >= artist_half {
            break;
        }
        if glyph.code == ' ' {
            split = i + 1;
        }
        used += glyph.width;
    }
    let first = join(&artist_glyphs, 0, split);
    canvas.put(artist_row, left, &first, Style::Artist, false);
    canvas.put(
        artist_row,
        left + display_width(&first) as i32,
        &join(&artist_glyphs, split, artist_glyphs.len()),
        Style::ArtistEnd,
        false,
    );
    let tab_row = artist_row + if compact { 1 } else { 2 };
    let tall_tabs = canvas.height >= 26;
    let mut column = left;
    for tab_overview in [true, false] {
        let selected = overview == tab_overview;
        let label = if tab_overview {
            " Overview "
        } else {
            " Lyrics "
        };
        let kind = if selected {
            Style::Selected
        } else {
            Style::Pill
        };
        if tall_tabs {
            let rule = "─".repeat(label.len());
            canvas.put(tab_row, column, &format!("╭{rule}╮"), kind, selected);
            canvas.put(tab_row + 1, column, &format!("│{label}│"), kind, selected);
            canvas.put(tab_row + 2, column, &format!("╰{rule}╯"), kind, selected);
        } else {
            let text = if selected {
                format!("({label})")
            } else {
                format!(" {label} ")
            };
            canvas.put(tab_row, column, &text, kind, selected);
        }
        column += label.len() as i32 + 4;
    }
    let divider_row = tab_row + if tall_tabs { 3 } else { 1 } + if compact { 0 } else { 1 };
    canvas.put(
        divider_row,
        left,
        &"─".repeat(width as usize),
        Style::Rule,
        false,
    );
    let body_row = divider_row + if canvas.height >= 24 { 2 } else { 1 };
    let status_row = canvas.height - if canvas.height >= 14 { 3 } else { 2 };
    let available = 1.max(status_row - body_row - if compact { 0 } else { 1 });
    let focused = match position {
        Some(value) if !lyrics.synced.is_empty() => active_line(&lyrics.synced, value + offset),
        _ => -1,
    };
    let mut rows: Vec<(i32, String)> = Vec::new();
    let mut append = |index: i32, text: &str| {
        for line in wrap_text(text, width) {
            rows.push((index, line));
        }
    };
    if overview {
        append(-1, "Now playing");
        append(-1, "");
        append(
            -1,
            &format!(
                "Status    {}",
                if status.is_empty() { "Stopped" } else { status }
            ),
        );
        append(-1, &format!("Position  {}", time_label(position)));
        append(
            -1,
            &format!(
                "Player    {}",
                if track.player.is_empty() {
                    "MPRIS"
                } else {
                    &track.player
                }
            ),
        );
        append(
            -1,
            &format!(
                "Album     {}",
                if track.album.is_empty() {
                    "Unknown album"
                } else {
                    &track.album
                }
            ),
        );
        append(
            -1,
            &format!(
                "Lyrics    {}{}",
                if lyrics.synced.is_empty() {
                    lyrics.plain.len()
                } else {
                    lyrics.synced.len()
                },
                if lyrics.synced.is_empty() {
                    " plain text lines"
                } else {
                    " synchronized lines"
                }
            ),
        );
        if !message.is_empty() {
            append(-1, "");
            append(-1, message);
        }
    } else if !message.is_empty() || !lyrics.has_lyrics() {
        append(
            -1,
            if message.is_empty() {
                "No lyrics to display."
            } else {
                message
            },
        );
    } else if !lyrics.synced.is_empty() {
        for (i, line) in lyrics.synced.iter().enumerate() {
            append(i as i32, &line.text);
        }
    } else {
        for (i, line) in lyrics.plain.iter().enumerate() {
            append(i as i32, line);
        }
    }
    let maximum = 0.max(rows.len() as i32 - available);
    let mut focus_row = 0;
    for (i, row) in rows.iter().enumerate() {
        if row.0 == focused {
            focus_row = i as i32;
            break;
        }
    }
    let automatic = if !lyrics.synced.is_empty() && !overview {
        (focus_row - available / 3).clamp(0, maximum)
    } else {
        0
    };
    let start = (if scroll < 0 { automatic } else { scroll }).clamp(0, maximum);
    for row in 0..available {
        if start + row >= rows.len() as i32 {
            break;
        }
        let line = &rows[(start + row) as usize];
        let current = !overview && !lyrics.synced.is_empty() && focused >= 0 && line.0 == focused;
        if current && !line.1.is_empty() {
            canvas.put(
                body_row + row,
                left - 1,
                &format!(" {} ", line.1),
                Style::Current,
                true,
            );
        } else {
            canvas.put(body_row + row, left, &line.1, Style::Text, false);
        }
    }
    let playback = format!(
        "{}  ·  {}  ·  {}",
        if status.is_empty() { "Stopped" } else { status },
        time_label(position),
        if track.player.is_empty() {
            "MPRIS"
        } else {
            &track.player
        }
    );
    let status_text = if notice.is_empty() { &playback } else { notice };
    canvas.put(
        status_row,
        left,
        &clip_text(status_text, width, true),
        Style::Muted,
        false,
    );
    let mut mode = if !lyrics.synced.is_empty() {
        "Synced lyrics".to_owned()
    } else if !lyrics.plain.is_empty() {
        "Plain lyrics".to_owned()
    } else {
        "Waiting for lyrics".to_owned()
    };
    if !lyrics.synced.is_empty() && position.is_none() {
        mode = "Playback time unavailable".to_owned();
    } else if !lyrics.synced.is_empty() && offset != 0.0 {
        mode = format!("Lyrics {offset:+.2}s");
    }
    if scroll >= 0 {
        mode = format!(
            "{}–{} / {}",
            start + 1,
            (start + available).min(rows.len() as i32),
            rows.len()
        );
    }
    if notice.is_empty() && display_width(&playback) + display_width(&mode) + 4 <= width as usize {
        canvas.put(
            status_row,
            left + width - display_width(&mode) as i32,
            &mode,
            Style::Muted,
            false,
        );
    }
    let mut footer = "Space pause  n/b tracks  ↑↓ scroll  Tab view  f follow  [/] sync  q quit";
    if display_width(footer) > width as usize {
        footer = "Space pause  ↑↓ scroll  Tab view  q quit";
    }
    if display_width(footer) > width as usize {
        footer = "Space pause  Tab  q quit";
    }
    canvas.put(
        canvas.height - 1,
        left,
        &clip_text(footer, width, false),
        Style::Muted,
        false,
    );
    canvas.finish()?;
    Ok((start, maximum))
}

pub fn live(options: &Options) -> Result<i32, String> {
    let mut signals = Signals::new([SIGINT, SIGTERM, SIGHUP, SIGQUIT, SIGWINCH])
        .map_err(|_| "Cannot install terminal signal handlers.".to_owned())?;
    let terminal = Terminal::new()?;
    let mut keyboard = Keyboard::default();
    let mut loader = LyricsLoader::default();
    let mut clock = PlaybackClock::new();
    let mut track = Track {
        title: "Waiting for music".to_owned(),
        artist: "Play a song in Spotify, VLC, or another MPRIS player".to_owned(),
        ..Track::default()
    };
    let mut lyrics = LyricsResult::default();
    let mut last_key = String::new();
    let mut status = String::new();
    let mut message = "Waiting for a song...".to_owned();
    let mut playback_error = String::new();
    let mut notice = String::new();
    // A negative row selects automatic following; nonnegative rows are manual.
    let mut scroll = -1i32;
    let mut viewport_start = 0;
    let mut viewport_maximum = 0;
    let mut overview = false;
    let mut initial = true;
    let mut offset = options.offset;
    let mut next_poll = 0.0;
    let mut notice_until = 0.0;
    let mut last_second: Option<i64> = None;
    let mut last_active = -2;
    let mut stopping = 0;

    while stopping == 0 {
        let mut resized = false;
        for signal in signals.pending() {
            if signal == SIGWINCH {
                resized = true;
            } else {
                stopping = signal;
            }
        }
        if stopping != 0 {
            break;
        }
        let now = monotonic_seconds();
        let timeout = if initial {
            0
        } else {
            ((next_poll - now) * 1000.0).clamp(0.0, 50.0) as u16
        };
        let key = keyboard.next(timeout)?;
        if keyboard.hangup {
            stopping = SIGHUP;
        }
        for signal in signals.pending() {
            if signal == SIGWINCH {
                resized = true;
            } else {
                stopping = signal;
            }
        }
        if stopping != 0 || matches!(key, Some(Key::Char('q' | 'Q' | '\u{3}'))) {
            break;
        }
        let mut redraw = initial || key.is_some() || resized;
        initial = false;

        match key {
            Some(Key::Char('\t') | Key::BackTab | Key::Left | Key::Right) => {
                overview = !overview;
                scroll = -1;
            }
            Some(Key::Char('1' | '2')) => {
                overview = key == Some(Key::Char('1'));
                scroll = -1;
            }
            Some(Key::Up) => scroll = 0.max(viewport_start - 1),
            Some(Key::PageUp) => scroll = 0.max(viewport_start - 5),
            Some(Key::Down) => scroll = viewport_maximum.min(viewport_start + 1),
            Some(Key::PageDown) => scroll = viewport_maximum.min(viewport_start + 5),
            Some(Key::Home) => scroll = 0,
            Some(Key::End) => scroll = viewport_maximum,
            Some(Key::Char('f' | 'F')) => scroll = -1,
            Some(Key::Char(']' | '+' | '=')) => {
                offset += 0.25;
                if offset.abs() < 1e12 {
                    offset = (offset * 100.0).round() / 100.0;
                }
            }
            Some(Key::Char('[' | '-' | '_')) => {
                offset -= 0.25;
                if offset.abs() < 1e12 {
                    offset = (offset * 100.0).round() / 100.0;
                }
            }
            Some(Key::Char('0')) => offset = 0.0,
            _ => {}
        }

        let command = key.and_then(playback_command);
        if let Some(command) = command {
            match run_playerctl(&[command.to_owned()], &options.player) {
                Ok(_) => notice.clear(),
                Err(error) => {
                    notice = format!("Playback control failed: {error}");
                    notice_until = monotonic_seconds() + 4.0;
                }
            }
        }
        if command.is_some() || monotonic_seconds() >= next_poll {
            let started = monotonic_seconds();
            match current_track(&options.player) {
                Ok(sample) => {
                    let sampled_at = (started + monotonic_seconds()) / 2.0;
                    let track_changed = sample.track.title != track.title
                        || sample.track.artist != track.artist
                        || sample.track.album != track.album
                        || sample.track.player != track.player
                        || sample.track.duration != track.duration
                        || sample.track.track_id != track.track_id;
                    let sample_changed =
                        track_changed || sample.status != status || !playback_error.is_empty();
                    if sample.track.player != track.player
                        || sample.track.track_id != track.track_id
                    {
                        scroll = -1;
                    }
                    clock.update(&sample.track, sample.position, &sample.status, sampled_at);
                    status = sample.status;
                    playback_error.clear();
                    track = sample.track;
                    let lyrics_key = track.lyrics_key();
                    if lyrics_key != last_key {
                        lyrics = LyricsResult::default();
                        message = "Loading lyrics...".to_owned();
                        loader.request(&track);
                        last_key = lyrics_key;
                        scroll = -1;
                    }
                    if sample_changed {
                        redraw = true;
                    }
                }
                Err(error) => {
                    if playback_error != error {
                        playback_error = error;
                        redraw = true;
                    }
                }
            }
            next_poll = monotonic_seconds() + options.refresh;
            if command.is_some() {
                redraw = true;
            }
        }
        if let Some(result) = loader.poll(&track) {
            message = result.message.clone();
            lyrics = result;
            redraw = true;
        }
        let position = clock.position();
        let second = position.and_then(|value| {
            (value.is_finite() && (0.0..9e18).contains(&value)).then_some(value as i64)
        });
        let focused = match position {
            Some(value) if !lyrics.synced.is_empty() => active_line(&lyrics.synced, value + offset),
            _ => -1,
        };
        if second != last_second || focused != last_active {
            redraw = true;
            last_second = second;
            last_active = focused;
        }
        if !notice.is_empty() && monotonic_seconds() >= notice_until {
            notice.clear();
            redraw = true;
        }
        if redraw {
            let viewport = draw(
                &terminal,
                &track,
                &lyrics,
                position,
                &status,
                if playback_error.is_empty() {
                    &message
                } else {
                    &playback_error
                },
                overview,
                scroll,
                &notice,
                offset,
            )?;
            viewport_start = viewport.0;
            viewport_maximum = viewport.1;
        }
    }
    loader.close();
    Ok(if stopping != 0 { 128 + stopping } else { 0 })
}
