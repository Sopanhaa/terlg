#include "util/text.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

static bool is_whitespace(wchar_t c) {
    return iswspace((wint_t)c) || c == 0x85 || c == 0xa0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200a) ||
           c == 0x2028 || c == 0x2029 || c == 0x202f || c == 0x205f || c == 0x3000 || (c >= 0x1c && c <= 0x1f);
}

/* Bytes used by the next character; 0 when they are not valid in this locale. */
static size_t next_character(tl_sv text, size_t offset, wchar_t *c, mbstate_t *state) {
    const size_t count = mbrtowc(c, text.data + offset, text.len - offset, state);
    if (count == (size_t)-1 || count == (size_t)-2) {
        memset(state, 0, sizeof *state);
        return 0;
    }
    return count ? count : 1;
}

tl_sv tl_trim(tl_sv text) {
    size_t begin = text.len, end = 0;
    mbstate_t state = {0};
    for (size_t i = 0; i < text.len;) {
        wchar_t c = 0;
        size_t count = next_character(text, i, &c, &state);
        if (!count) {
            c = (unsigned char)text.data[i];
            count = 1;
        }
        if (!is_whitespace(c)) {
            if (begin == text.len) begin = i;
            end = i + count;
        }
        i += count;
    }
    return begin == text.len ? tl_sv_n("", 0) : tl_sv_sub(text, begin, end - begin);
}

tl_str tl_lowercase(tl_sv text) {
    tl_str result = {0};
    mbstate_t input = {0}, output = {0};
    for (size_t i = 0; i < text.len;) {
        wchar_t c = 0;
        const size_t count = next_character(text, i, &c, &input);
        if (!count) {
            tl_str_push(&result, (char)tolower((unsigned char)text.data[i++]));
            continue;
        }
        /* Common case-fold expansions not supplied by towlower. */
        if (c == 0xdf || c == 0x1e9e) {
            tl_str_append_c(&result, "ss");
        } else {
            c = (wchar_t)towlower((wint_t)c);
            if (c == 0x3c2) c = 0x3c3;
            char encoded[MB_LEN_MAX];
            const size_t written = wcrtomb(encoded, c, &output);
            if (written == (size_t)-1) {
                memset(&output, 0, sizeof output);
                tl_str_append(&result, tl_sv_sub(text, i, count));
            } else {
                tl_str_append(&result, tl_sv_n(encoded, written));
            }
        }
        i += count;
    }
    return result;
}

void tl_append_utf8(tl_str *out, uint32_t code) {
    if (code <= 0x7f) {
        tl_str_push(out, (char)code);
    } else if (code <= 0x7ff) {
        tl_str_push(out, (char)(0xc0 | (code >> 6)));
        tl_str_push(out, (char)(0x80 | (code & 0x3f)));
    } else if (code <= 0xffff) {
        tl_str_push(out, (char)(0xe0 | (code >> 12)));
        tl_str_push(out, (char)(0x80 | ((code >> 6) & 0x3f)));
        tl_str_push(out, (char)(0x80 | (code & 0x3f)));
    } else {
        tl_str_push(out, (char)(0xf0 | (code >> 18)));
        tl_str_push(out, (char)(0x80 | ((code >> 12) & 0x3f)));
        tl_str_push(out, (char)(0x80 | ((code >> 6) & 0x3f)));
        tl_str_push(out, (char)(0x80 | (code & 0x3f)));
    }
}

bool tl_read_utf8(tl_sv text, size_t *offset, uint32_t *code, const char **error) {
    if (*offset >= text.len) {
        *error = "Incomplete UTF-8 text";
        return false;
    }
    const unsigned char first = (unsigned char)text.data[(*offset)++];
    if (first < 0x80) {
        *code = first;
        return true;
    }
    const unsigned length = first >= 0xc2 && first <= 0xdf ? 2 : first >= 0xe0 && first <= 0xef ? 3
                          : first >= 0xf0 && first <= 0xf4 ? 4 : 0;
    if (!length || *offset + length - 1 > text.len) {
        *error = "Invalid UTF-8 text";
        return false;
    }
    uint32_t value = first & ((1u << (7 - length)) - 1);
    for (unsigned i = 1; i < length; ++i) {
        const unsigned char next = (unsigned char)text.data[(*offset)++];
        if ((next & 0xc0) != 0x80) {
            *error = "Invalid UTF-8 continuation";
            return false;
        }
        value = (value << 6) | (next & 0x3f);
    }
    if ((length == 3 && value < 0x800) || (length == 4 && value < 0x10000) || value > 0x10ffff ||
        (value >= 0xd800 && value <= 0xdfff)) {
        *error = "Invalid UTF-8 code point";
        return false;
    }
    *code = value;
    return true;
}

/* Folding must not depend on the user's locale, so it uses its own handle. */
static locale_t fold_locale;
static pthread_once_t fold_locale_once = PTHREAD_ONCE_INIT;

static void open_fold_locale(void) {
    static const char *const names[] = {"C.UTF-8", "", "C"};
    for (size_t i = 0; !fold_locale && i < sizeof names / sizeof *names; ++i)
        fold_locale = newlocale(LC_CTYPE_MASK, names[i], (locale_t)0);
}

tl_str tl_fold(tl_sv text, bool alphanumeric_only) {
    pthread_once(&fold_locale_once, open_fold_locale);
    tl_str result = {0};
    for (size_t offset = 0; offset < text.len;) {
        uint32_t code;
        const char *error;
        if (!tl_read_utf8(text, &offset, &code, &error)) continue;
        /* Common case-fold expansions absent from the C library. */
        if (code == 0xdf || code == 0x1e9e) {
            tl_str_append_c(&result, "ss");
            continue;
        }
        if (code == 0x130) {
            tl_str_push(&result, 'i');
            if (!alphanumeric_only) tl_append_utf8(&result, 0x307);
            continue;
        }
        if (code == 0x3c2) code = 0x3c3;
        const wint_t letter = (wint_t)code;
        if (alphanumeric_only && !iswalpha_l(letter, fold_locale) && !iswdigit_l(letter, fold_locale)) continue;
        tl_append_utf8(&result, (uint32_t)towlower_l(letter, fold_locale));
    }
    return result;
}

bool tl_same_words(tl_sv a, tl_sv b) {
    tl_str left = tl_fold(a, true), right = tl_fold(b, true);
    const bool same = tl_sv_eq(tl_str_sv(&left), tl_str_sv(&right));
    tl_str_free(&left);
    tl_str_free(&right);
    return same;
}

tl_strs tl_split_lines(tl_sv text) {
    tl_strs lines = {0};
    size_t start = 0;
    for (size_t i = 0; i < text.len; ++i) {
        if (text.data[i] != '\r' && text.data[i] != '\n') continue;
        tl_strs_push(&lines, tl_sv_sub(text, start, i - start));
        if (text.data[i] == '\r' && i + 1 < text.len && text.data[i + 1] == '\n') ++i;
        start = i + 1;
    }
    if (start < text.len) tl_strs_push(&lines, tl_sv_sub(text, start, TL_NPOS));
    return lines;
}

bool tl_parse_double(tl_sv text, double *value) {
    if (!text.len) return false;
    tl_str copy = tl_str_copy(text);
    char *end = copy.data;
    errno = 0;
    const double parsed = strtod(copy.data, &end);
    const bool valid = end == copy.data + copy.len && errno != ERANGE && isfinite(parsed);
    tl_str_free(&copy);
    if (valid) *value = parsed;
    return valid;
}
