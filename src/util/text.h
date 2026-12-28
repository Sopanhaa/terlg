#ifndef TL_UTIL_TEXT_H
#define TL_UTIL_TEXT_H

#include "util/str.h"

#include <stdint.h>

/* The part of text without leading/trailing Unicode whitespace. Borrows text. */
tl_sv tl_trim(tl_sv text);

/* Lowercase in the current locale, with common case-fold expansions. */
tl_str tl_lowercase(tl_sv text);

/* Case-folded in a UTF-8 locale, for comparisons. Invalid UTF-8 is dropped.
 * With alphanumeric_only, everything except letters and digits is dropped. */
tl_str tl_fold(tl_sv text, bool alphanumeric_only);

/* Whether two texts fold to the same letters and digits. */
bool tl_same_words(tl_sv a, tl_sv b);

/* Splits on \n, \r and \r\n. A final line break does not add an empty line. */
tl_strs tl_split_lines(tl_sv text);

/* Parses all of text as a finite number. */
bool tl_parse_double(tl_sv text, double *value);

void tl_append_utf8(tl_str *out, uint32_t code);

/* Reads one code point and advances *offset. On failure returns false, sets
 * *error to a static message, and has advanced past the bytes it examined. */
bool tl_read_utf8(tl_sv text, size_t *offset, uint32_t *code, const char **error);

#endif
