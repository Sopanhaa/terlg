#ifndef TL_UTIL_STR_H
#define TL_UTIL_STR_H

#include <stdbool.h>
#include <stddef.h>

/*
 * Length-aware strings. Player metadata and remote lyrics may contain NUL
 * bytes, so a length always travels with the data.
 *
 * tl_sv   borrows bytes owned by someone else and is passed by value.
 * tl_str  owns its bytes. A zeroed tl_str is a valid empty string; release it
 *         with tl_str_free(). The data is always NUL-terminated.
 * tl_strs owns a list of tl_str. A zeroed tl_strs is a valid empty list.
 *
 * Running out of memory prints a message and aborts; no caller handles it.
 */
#define TL_NPOS ((size_t)-1)

typedef struct {
    const char *data;
    size_t len;
} tl_sv;

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} tl_str;

typedef struct {
    tl_str *items;
    size_t len;
    size_t cap;
} tl_strs;

/* Allocation helpers that never return NULL. tl_grow() makes room for one more
 * item of the given size and updates *cap. */
void *tl_alloc_zeroed(size_t count, size_t size);
void *tl_grow(void *items, size_t len, size_t *cap, size_t size);

tl_sv tl_sv_c(const char *text);
tl_sv tl_sv_n(const char *data, size_t len);
/* The part of text starting at begin, at most len bytes (TL_NPOS: the rest). */
tl_sv tl_sv_sub(tl_sv text, size_t begin, size_t len);
bool tl_sv_eq(tl_sv a, tl_sv b);
bool tl_sv_eq_c(tl_sv a, const char *b);
/* Byte order, shorter first on a tie. */
int tl_sv_compare(tl_sv a, tl_sv b);
/* Whether text contains exactly the prefix at offset. */
bool tl_sv_at(tl_sv text, size_t offset, const char *prefix);
size_t tl_sv_find(tl_sv text, const char *needle, size_t from);
size_t tl_sv_find_any(tl_sv text, const char *chars, size_t from);

/* NUL-terminated contents; "" when empty. Valid until the string changes. */
const char *tl_str_c(const tl_str *text);
tl_sv tl_str_sv(const tl_str *text);
void tl_str_free(tl_str *text);
void tl_str_clear(tl_str *text);
void tl_str_push(tl_str *text, char ch);
void tl_str_append(tl_str *text, tl_sv more);
void tl_str_append_c(tl_str *text, const char *more);
void tl_str_appendf(tl_str *text, const char *format, ...) __attribute__((format(printf, 2, 3)));
void tl_str_set(tl_str *text, tl_sv value);
void tl_str_truncate(tl_str *text, size_t len);
tl_str tl_str_copy(tl_sv value);
/* Appends "<length>:<value>", so joined fields can never be confused. */
void tl_str_append_field(tl_str *text, tl_sv value);

void tl_strs_free(tl_strs *list);
void tl_strs_push(tl_strs *list, tl_sv value);
/* Moves value into the list; the caller must not free it afterwards. */
void tl_strs_push_owned(tl_strs *list, tl_str value);

#endif
