#include "ui/text_layout.h"
#include "util/text.h"

#include <locale.h>
#include <pthread.h>
#include <stdlib.h>
#include <wchar.h>

#define ELLIPSIS "\u2026"

/* wcwidth() needs a UTF-8 locale, whatever the user's locale is. */
static locale_t utf8_locale;
static pthread_once_t utf8_locale_once = PTHREAD_ONCE_INIT;

static void open_utf8_locale(void) {
    utf8_locale = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    if (!utf8_locale) utf8_locale = newlocale(LC_CTYPE_MASK, "en_US.UTF-8", (locale_t)0);
}

static bool in_range(uint32_t c, uint32_t first, uint32_t last) {
    return c >= first && c <= last;
}

static bool is_combining(uint32_t c) {
    return in_range(c, 0x0300, 0x036f) || in_range(c, 0x1ab0, 0x1aff) || in_range(c, 0x1dc0, 0x1dff) ||
           in_range(c, 0x20d0, 0x20ff) || in_range(c, 0xfe00, 0xfe0f) || in_range(c, 0xfe20, 0xfe2f) ||
           in_range(c, 0xe0100, 0xe01ef);
}

static bool is_wide(uint32_t c) {
    return in_range(c, 0x1100, 0x115f) || c == 0x2329 || c == 0x232a ||
           (in_range(c, 0x2e80, 0xa4cf) && c != 0x303f) || in_range(c, 0xac00, 0xd7a3) ||
           in_range(c, 0xf900, 0xfaff) || in_range(c, 0xfe10, 0xfe19) || in_range(c, 0xfe30, 0xfe6f) ||
           in_range(c, 0xff00, 0xff60) || in_range(c, 0xffe0, 0xffe6) || in_range(c, 0x1f300, 0x1faff) ||
           in_range(c, 0x20000, 0x3fffd);
}

static int character_width(uint32_t c) {
    const int width = wcwidth((wchar_t)c);
    if (width >= 0) return width;
    /* The C library does not know this character. */
    if (is_combining(c)) return 0;
    return is_wide(c) ? 2 : 1;
}

/* Terminal controls and invisible or direction-changing formatting. */
static bool is_control(uint32_t c) {
    return c < 0x20 || in_range(c, 0x7f, 0x9f) || c == 0x00ad || c == 0x061c || c == 0x180e ||
           in_range(c, 0x200b, 0x200f) || in_range(c, 0x2028, 0x202e) || in_range(c, 0x2060, 0x206f) ||
           c == 0xfeff || in_range(c, 0xfff9, 0xfffb) || in_range(c, 0xe0000, 0xe007f);
}

static void push_glyph(tl_glyphs *glyphs, tl_sv text, uint32_t code, int width) {
    glyphs->items = tl_grow(glyphs->items, glyphs->len, &glyphs->cap, sizeof *glyphs->items);
    tl_glyph *glyph = &glyphs->items[glyphs->len++];
    *glyph = (tl_glyph){.code = code, .width = width};
    for (size_t i = 0; i < text.len && i < sizeof glyph->text - 1; ++i) glyph->text[i] = text.data[i];
}

tl_glyphs tl_glyphs_read(tl_sv text) {
    pthread_once(&utf8_locale_once, open_utf8_locale);
    const locale_t previous = utf8_locale ? uselocale(utf8_locale) : (locale_t)0;
    tl_glyphs glyphs = {0};
    size_t column = 0;
    for (size_t i = 0; i < text.len;) {
        const size_t begin = i;
        uint32_t code;
        const char *error;
        if (!tl_read_utf8(text, &i, &code, &error)) {
            i = begin + 1; /* Replace one byte at a time. */
            push_glyph(&glyphs, tl_sv_c("\ufffd"), 0xfffd, 1);
            ++column;
        } else if (code == '\t') {
            const size_t spaces = 4 - column % 4;
            for (size_t j = 0; j < spaces; ++j) push_glyph(&glyphs, tl_sv_c(" "), ' ', 1);
            column += spaces;
        } else {
            if (is_control(code)) push_glyph(&glyphs, tl_sv_c(" "), ' ', 1);
            else push_glyph(&glyphs, tl_sv_sub(text, begin, i - begin), code, character_width(code));
            column = code == '\n' || code == '\r' ? 0 : column + 1;
        }
    }
    if (previous) uselocale(previous);
    return glyphs;
}

void tl_glyphs_free(tl_glyphs *glyphs) {
    free(glyphs->items);
    *glyphs = (tl_glyphs){0};
}

tl_str tl_glyphs_join(const tl_glyphs *glyphs, size_t begin, size_t end) {
    tl_str text = {0};
    for (size_t i = begin; i < end; ++i) tl_str_append_c(&text, glyphs->items[i].text);
    return text;
}

static int total_width(const tl_glyphs *glyphs) {
    int width = 0;
    for (size_t i = 0; i < glyphs->len; ++i) width += glyphs->items[i].width;
    return width;
}

int tl_display_width(tl_sv text) {
    tl_glyphs glyphs = tl_glyphs_read(text);
    const int width = total_width(&glyphs);
    tl_glyphs_free(&glyphs);
    return width;
}

tl_str tl_clip_text(tl_sv text, int width, bool ellipsis) {
    if (width < 1) return (tl_str){0};
    tl_glyphs glyphs = tl_glyphs_read(text);
    size_t end = glyphs.len;
    const bool clipped = total_width(&glyphs) > width;
    if (clipped) {
        const int available = width - (ellipsis ? 1 : 0);
        int used = 0;
        for (end = 0; end < glyphs.len && used + glyphs.items[end].width <= available; ++end)
            used += glyphs.items[end].width;
    }
    tl_str result = tl_glyphs_join(&glyphs, 0, end);
    if (clipped && ellipsis) tl_str_append_c(&result, ELLIPSIS);
    tl_glyphs_free(&glyphs);
    return result;
}

tl_strs tl_wrap_text(tl_sv text, int width) {
    tl_strs lines = {0};
    tl_glyphs glyphs = {0};
    if (width >= 1) glyphs = tl_glyphs_read(text);
    size_t begin = 0, end = glyphs.len;
    while (begin < end && glyphs.items[begin].code == ' ') ++begin;
    while (end > begin && glyphs.items[end - 1].code == ' ') --end;
    if (begin == end) tl_strs_push(&lines, tl_sv_n("", 0));
    while (begin < end) {
        size_t stop = begin, space = begin;
        int used = 0;
        while (stop < end && used + glyphs.items[stop].width <= width) {
            if (glyphs.items[stop].code == ' ') space = stop;
            used += glyphs.items[stop++].width;
        }
        if (stop < end && space > begin) stop = space;
        if (stop == begin) {
            /* A wide character in a one-cell column. */
            tl_strs_push(&lines, tl_sv_c("?"));
            ++begin;
        } else {
            tl_strs_push_owned(&lines, tl_glyphs_join(&glyphs, begin, stop));
            begin = stop;
        }
        while (begin < end && glyphs.items[begin].code == ' ') ++begin;
    }
    tl_glyphs_free(&glyphs);
    return lines;
}
