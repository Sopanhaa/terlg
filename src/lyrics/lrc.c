#include "lyrics/lrc.h"
#include "lyrics/json.h"
#include "util/text.h"

#include <stdlib.h>

#define MAXIMUM_LINES ((size_t)100000)
#define MAXIMUM_LINE_TAGS ((size_t)1024)
#define MAXIMUM_EXPANDED_BYTES ((size_t)16 * 1024 * 1024)

/* Reads up to maximum digits and returns how many there were. */
static size_t read_digits(tl_sv text, size_t offset, size_t maximum, int *value) {
    size_t count = 0;
    *value = 0;
    while (count < maximum && offset + count < text.len) {
        const char ch = text.data[offset + count];
        if (ch < '0' || ch > '9') break;
        *value = *value * 10 + (ch - '0');
        ++count;
    }
    return count;
}

static bool has_char(tl_sv text, size_t offset, char ch) {
    return offset < text.len && text.data[offset] == ch;
}

/* Matches [m:ss], [mm:ss] or [mm:ss.x] with up to three decimals. Returns the
 * tag's length, or 0. */
static size_t match_tag(tl_sv text, size_t begin, double *seconds) {
    static const double scale[] = {1, 10, 100, 1000};
    size_t at = begin;
    int minutes, whole, fraction = 0;
    if (!has_char(text, at++, '[')) return 0;
    size_t digits = read_digits(text, at, 2, &minutes);
    at += digits;
    if (!digits || !has_char(text, at++, ':')) return 0;
    if (read_digits(text, at, 2, &whole) != 2) return 0;
    at += 2;
    digits = 0;
    if (has_char(text, at, '.')) {
        digits = read_digits(text, ++at, 3, &fraction);
        if (!digits) return 0;
        at += digits;
    }
    if (!has_char(text, at++, ']')) return 0;
    *seconds = minutes * 60 + whole;
    if (digits) *seconds += fraction / scale[digits];
    return at - begin;
}

void tl_timed_lines_push(tl_timed_lines *lines, double time, tl_sv text) {
    lines->items = tl_grow(lines->items, lines->len, &lines->cap, sizeof *lines->items);
    lines->items[lines->len++] = (tl_timed_line){time, tl_str_copy(text)};
}

void tl_timed_lines_free(tl_timed_lines *lines) {
    for (size_t i = 0; i < lines->len; ++i) tl_str_free(&lines->items[i].text);
    free(lines->items);
    *lines = (tl_timed_lines){0};
}

typedef struct {
    tl_timed_line line;
    size_t order;
} ordered_line;

static int compare_lines(const void *left, const void *right) {
    const ordered_line *a = left, *b = right;
    if (a->line.time != b->line.time) return a->line.time < b->line.time ? -1 : 1;
    return (a->order > b->order) - (a->order < b->order);
}

/* Sorts by time; lines with equal times keep their order. */
static void sort_lines(tl_timed_lines *lines) {
    if (lines->len < 2) return;
    ordered_line *sorted = tl_alloc_zeroed(lines->len, sizeof *sorted);
    for (size_t i = 0; i < lines->len; ++i) sorted[i] = (ordered_line){lines->items[i], i};
    qsort(sorted, lines->len, sizeof *sorted, compare_lines);
    for (size_t i = 0; i < lines->len; ++i) lines->items[i] = sorted[i].line;
    free(sorted);
}

/* Adds one source line once per timestamp. Returns false past a limit. */
static bool add_line(tl_timed_lines *lines, tl_sv raw, size_t *expanded_bytes) {
    double times[MAXIMUM_LINE_TAGS];
    size_t count = 0, start = 0;
    tl_str text = {0};
    bool valid = true;
    for (size_t i = 0; i < raw.len;) {
        double seconds;
        const size_t length = match_tag(raw, i, &seconds);
        if (!length) {
            ++i;
            continue;
        }
        if (count == MAXIMUM_LINE_TAGS) {
            valid = false;
            break;
        }
        times[count++] = seconds;
        tl_str_append(&text, tl_sv_sub(raw, start, i - start));
        i += length;
        start = i;
    }
    if (valid && count) {
        tl_str_append(&text, tl_sv_sub(raw, start, TL_NPOS));
        const tl_sv lyric = tl_trim(tl_str_sv(&text));
        valid = lines->len + count <= MAXIMUM_LINES &&
                (!lyric.len || count <= (MAXIMUM_EXPANDED_BYTES - *expanded_bytes) / lyric.len);
        if (valid) {
            *expanded_bytes += count * lyric.len;
            for (size_t i = 0; i < count; ++i) tl_timed_lines_push(lines, times[i], lyric);
        }
    }
    tl_str_free(&text);
    return valid;
}

tl_timed_lines tl_parse_lrc(tl_sv text) {
    tl_timed_lines lines = {0};
    if (text.len > TL_JSON_MAXIMUM_SIZE) return lines;
    tl_strs raw = tl_split_lines(text);
    size_t expanded_bytes = 0;
    bool valid = true;
    for (size_t i = 0; valid && i < raw.len; ++i) valid = add_line(&lines, tl_str_sv(&raw.items[i]), &expanded_bytes);
    tl_strs_free(&raw);
    if (valid) sort_lines(&lines);
    else tl_timed_lines_free(&lines);
    return lines;
}

int tl_active_line(const tl_timed_lines *lines, double position) {
    size_t low = 0, high = lines->len;
    while (low < high) {
        const size_t middle = low + (high - low) / 2;
        if (position < lines->items[middle].time) high = middle;
        else low = middle + 1;
    }
    return (int)low - 1;
}
