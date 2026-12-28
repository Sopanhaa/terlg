#ifndef TL_TESTS_TEST_H
#define TL_TESTS_TEST_H

#include "util/str.h"

#include <stdio.h>
#include <stdlib.h>

/* Stops the test program with the failing line and a description. */
#define CHECK(condition, message)                                                             \
    do {                                                                                      \
        if (!(condition)) {                                                                   \
            fprintf(stderr, "%s:%d: FAIL: %s (%s)\n", __FILE__, __LINE__, message, #condition); \
            exit(1);                                                                          \
        }                                                                                     \
    } while (0)

/* A string literal that may contain NUL bytes. */
#define LIT(text) tl_sv_n(text, sizeof(text) - 1)

/* Compares an owned string with a literal, then frees it. */
static inline bool take_equals(tl_str text, tl_sv expected) {
    const bool equal = tl_sv_eq(tl_str_sv(&text), expected);
    if (!equal) fprintf(stderr, "got: \"%s\"\n", tl_str_c(&text));
    tl_str_free(&text);
    return equal;
}

static inline bool contains(const tl_str *text, const char *needle) {
    return tl_sv_find(tl_str_sv(text), needle, 0) != TL_NPOS;
}

#endif
