#include "app.h"
#include "test.h"
#include "ui/text_layout.h"

static bool clips(tl_sv text, int width, bool ellipsis, tl_sv expected) {
    return take_equals(tl_clip_text(text, width, ellipsis), expected);
}

/* Wraps text and joins the lines with '|'. */
static bool wraps(tl_sv text, int width, const char *expected) {
    tl_strs lines = tl_wrap_text(text, width);
    tl_str joined = {0};
    for (size_t i = 0; i < lines.len; ++i) {
        if (i) tl_str_push(&joined, '|');
        tl_str_append(&joined, tl_str_sv(&lines.items[i]));
    }
    const bool some = lines.len > 0;
    tl_strs_free(&lines);
    return take_equals(joined, tl_sv_c(expected)) && some;
}

static void test_width_and_clipping(void) {
    CHECK(tl_display_width(LIT("")) == 0, "empty text width");
    CHECK(tl_display_width(LIT("hello")) == 5, "ASCII text width");
    CHECK(tl_display_width(LIT("\u4e16\u754c")) == 4, "CJK characters occupy two cells");
    CHECK(tl_display_width(LIT("e\u0301")) == 1, "combining accents occupy no cells");
    CHECK(tl_display_width(LIT("\U0001f3b5")) == 2, "emoji occupies two cells");
    CHECK(clips(LIT("\u4e16\u754cabc"), 3, false, LIT("\u4e16")), "clip does not split wide characters");
    CHECK(clips(LIT("\u4e16\u754cabc"), 3, true, LIT("\u4e16\u2026")), "ellipsis reserves one terminal cell");
    CHECK(clips(LIT("hello"), 5, true, LIT("hello")), "fitting text has no ellipsis");
    CHECK(clips(LIT("hello"), 1, true, LIT("\u2026")), "one-cell ellipsis");
    CHECK(clips(LIT("hello"), 0, false, LIT("")), "zero-width clip");
    CHECK(clips(LIT("hello"), -5, true, LIT("")), "negative-width clip");
    CHECK(clips(LIT("e\u0301x"), 1, false, LIT("e\u0301")), "clip preserves combining accent");
}

static void test_sanitizing(void) {
    CHECK(clips(LIT("a\tb"), 20, false, LIT("a   b")), "tabs expand to four-column stops");
    CHECK(clips(LIT("a\n\rb"), 20, false, LIT("a  b")), "newlines cannot move the cursor");
    CHECK(clips(LIT("\x1b[31mred"), 40, false, LIT(" [31mred")), "ANSI escape injection is sanitized");
    CHECK(clips(LIT("a\0b"), 10, false, LIT("a b")), "NUL is sanitized");
    CHECK(clips(LIT("a\xc2\x9b" "31m"), 20, false, LIT("a 31m")), "C1 CSI injection is sanitized");
    CHECK(clips(LIT("a\u202eb"), 20, false, LIT("a b")), "bidirectional override is sanitized");
    CHECK(clips(LIT("\xffx"), 20, false, LIT("\ufffdx")), "invalid UTF-8 is replaced");
    CHECK(clips(LIT("\xe4\xb8"), 20, false, LIT("\ufffd\ufffd")), "truncated UTF-8 is replaced");
}

static void test_wrapping(void) {
    CHECK(wraps(LIT("one two three"), 7, "one|two|three"), "wrapping preserves complete words");
    CHECK(wraps(LIT("abcdefgh"), 3, "abc|def|gh"), "long words wrap without losing letters");
    CHECK(wraps(LIT("\u4e16\u754c\u4e16\u754c"), 4, "\u4e16\u754c|\u4e16\u754c"), "CJK wrapping respects cell widths");
    CHECK(wraps(LIT("\u4e16"), 1, "?"), "too-wide glyph cannot cause a wrapping loop");
    CHECK(wraps(LIT("  "), 8, ""), "blank stanza line is preserved");
    CHECK(wraps(LIT("text"), 0, ""), "zero-width wrapping");
    tl_strs lines = tl_wrap_text(LIT("\u4e16\u754c e\u0301 sample lyrics \U0001f3b5"), 8);
    for (size_t i = 0; i < lines.len; ++i)
        CHECK(tl_display_width(tl_str_sv(&lines.items[i])) <= 8, "wrapped Unicode line fits terminal");
    tl_strs_free(&lines);
}

static bool command_is(int key, const char *expected) {
    const char *command = tl_playback_command(key);
    return command && tl_sv_eq_c(tl_sv_c(command), expected);
}

static void test_playback_keys(void) {
    CHECK(command_is(' ', "play-pause"), "space toggles playback");
    CHECK(command_is('n', "next") && command_is('N', "next"), "next track shortcuts");
    CHECK(command_is('b', "previous") && command_is('B', "previous"), "previous track shortcuts");
    const int others[] = {'x', 'p', 'q', '\t', '[', ']', 1000, -1};
    for (size_t i = 0; i < sizeof others / sizeof *others; ++i)
        CHECK(!tl_playback_command(others[i]), "unrelated keys cannot control playback");
}

int main(void) {
    test_width_and_clipping();
    test_sanitizing();
    test_wrapping();
    test_playback_keys();
    puts("UI helper tests passed.");
    return 0;
}
