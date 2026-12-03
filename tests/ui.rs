use terminal_lyrics::ui::{Key, clip_text, display_width, playback_command, wrap_text};

#[test]
fn display_width_counts_terminal_cells() {
    assert_eq!(display_width(""), 0, "empty text width");
    assert_eq!(display_width("hello"), 5, "ASCII text width");
    assert_eq!(display_width("世界"), 4, "CJK characters occupy two cells");
    assert_eq!(
        display_width("e\u{301}"),
        1,
        "combining accents occupy no cells"
    );
    assert_eq!(display_width("🎵"), 2, "emoji occupies two cells");
}

#[test]
fn clipping_respects_cell_widths() {
    assert_eq!(
        clip_text("世界abc", 3, false),
        "世",
        "clip does not split wide characters"
    );
    assert_eq!(
        clip_text("世界abc", 3, true),
        "世…",
        "ellipsis reserves one terminal cell"
    );
    assert_eq!(clip_text("hello", 1, true), "…", "one-cell ellipsis");
    assert_eq!(clip_text("hello", 0, false), "", "zero-width clip");
    assert_eq!(clip_text("hello", -5, true), "", "negative-width clip");
    assert_eq!(
        clip_text("e\u{301}x", 1, false),
        "e\u{301}",
        "clip preserves combining accent"
    );
}

#[test]
fn controls_and_invalid_utf8_are_sanitized() {
    assert_eq!(
        clip_text("a\tb", 20, false),
        "a   b",
        "tabs expand to four-column stops"
    );
    assert_eq!(
        clip_text("a\n\rb", 20, false),
        "a  b",
        "newlines cannot move the cursor"
    );
    assert!(
        !clip_text("\x1b[31mred", 40, false).contains('\x1b'),
        "ANSI escape injection is sanitized"
    );
    assert_eq!(
        clip_text([b'a', 0, b'b'], 10, false),
        "a b",
        "NUL is sanitized"
    );
    assert_eq!(
        clip_text([b'a', 0xc2, 0x9b, b'3', b'1', b'm'], 20, false),
        "a 31m",
        "C1 CSI injection is sanitized"
    );
    assert!(
        !clip_text("a\u{202e}b", 20, false).contains('\u{202e}'),
        "bidirectional override is sanitized"
    );
    assert_eq!(
        clip_text([0xff, b'x'], 20, false),
        "\u{fffd}x",
        "invalid UTF-8 is replaced"
    );
    assert_eq!(
        clip_text([0xe4, 0xb8], 20, false),
        "\u{fffd}\u{fffd}",
        "truncated UTF-8 is replaced once per invalid byte"
    );
}

#[test]
fn wrapping_preserves_words_and_unicode_widths() {
    assert_eq!(
        wrap_text("one two three", 7),
        ["one", "two", "three"],
        "wrapping preserves complete words"
    );
    assert_eq!(
        wrap_text("abcdefgh", 3),
        ["abc", "def", "gh"],
        "long words wrap without losing letters"
    );
    assert_eq!(
        wrap_text("世界世界", 4),
        ["世界", "世界"],
        "CJK wrapping respects cell widths"
    );
    assert_eq!(
        wrap_text("世", 1),
        ["?"],
        "too-wide glyph cannot cause a wrapping loop"
    );
    assert_eq!(wrap_text("  ", 8), [""], "blank stanza line is preserved");
    assert_eq!(wrap_text("text", 0), [""], "zero-width wrapping");
    for line in wrap_text("世界 e\u{301} sample lyrics 🎵", 8) {
        assert!(
            display_width(&line) <= 8,
            "wrapped Unicode line fits terminal: {line:?}"
        );
    }
}

#[test]
fn only_playback_shortcuts_control_playback() {
    assert_eq!(playback_command(Key::Char(' ')), Some("play-pause"));
    assert_eq!(playback_command(Key::Char('n')), Some("next"));
    assert_eq!(playback_command(Key::Char('N')), Some("next"));
    assert_eq!(playback_command(Key::Char('b')), Some("previous"));
    assert_eq!(playback_command(Key::Char('B')), Some("previous"));
    for key in [
        Key::Char('x'),
        Key::Char('p'),
        Key::Char('q'),
        Key::Char('\t'),
        Key::Char('['),
        Key::Char(']'),
        Key::Up,
    ] {
        assert_eq!(
            playback_command(key),
            None,
            "unrelated keys cannot control playback"
        );
    }
}
