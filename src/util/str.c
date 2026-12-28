#include "util/str.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static _Noreturn void out_of_memory(void) {
    fputs("terlg: out of memory\n", stderr);
    abort();
}

void *tl_alloc_zeroed(size_t count, size_t size) {
    void *memory = calloc(count ? count : 1, size);
    if (!memory) out_of_memory();
    return memory;
}

void *tl_grow(void *items, size_t len, size_t *cap, size_t size) {
    if (len < *cap) return items;
    size_t larger = *cap ? *cap * 2 : 8;
    if (larger < *cap || larger > SIZE_MAX / size) out_of_memory();
    void *memory = realloc(items, larger * size);
    if (!memory) out_of_memory();
    *cap = larger;
    return memory;
}

tl_sv tl_sv_n(const char *data, size_t len) {
    return (tl_sv){len ? data : "", len};
}

tl_sv tl_sv_c(const char *text) {
    return tl_sv_n(text, strlen(text));
}

tl_sv tl_sv_sub(tl_sv text, size_t begin, size_t len) {
    if (begin >= text.len) return tl_sv_n("", 0);
    const size_t rest = text.len - begin;
    return tl_sv_n(text.data + begin, len < rest ? len : rest);
}

bool tl_sv_eq(tl_sv a, tl_sv b) {
    return a.len == b.len && (a.len == 0 || memcmp(a.data, b.data, a.len) == 0);
}

bool tl_sv_eq_c(tl_sv a, const char *b) {
    return tl_sv_eq(a, tl_sv_c(b));
}

int tl_sv_compare(tl_sv a, tl_sv b) {
    const size_t shared = a.len < b.len ? a.len : b.len;
    const int order = shared ? memcmp(a.data, b.data, shared) : 0;
    if (order) return order;
    return (a.len > b.len) - (a.len < b.len);
}

bool tl_sv_at(tl_sv text, size_t offset, const char *prefix) {
    const size_t len = strlen(prefix);
    return offset <= text.len && len <= text.len - offset && memcmp(text.data + offset, prefix, len) == 0;
}

size_t tl_sv_find(tl_sv text, const char *needle, size_t from) {
    if (from > text.len) return TL_NPOS;
    const char *found = memmem(text.data + from, text.len - from, needle, strlen(needle));
    return found ? (size_t)(found - text.data) : TL_NPOS;
}

size_t tl_sv_find_any(tl_sv text, const char *chars, size_t from) {
    const size_t count = strlen(chars);
    for (size_t i = from; i < text.len; ++i) {
        if (memchr(chars, text.data[i], count)) return i;
    }
    return TL_NPOS;
}

const char *tl_str_c(const tl_str *text) {
    return text->data ? text->data : "";
}

tl_sv tl_str_sv(const tl_str *text) {
    return tl_sv_n(text->data, text->len);
}

void tl_str_free(tl_str *text) {
    free(text->data);
    *text = (tl_str){0};
}

void tl_str_truncate(tl_str *text, size_t len) {
    if (len >= text->len) return;
    text->len = len;
    text->data[len] = '\0';
}

void tl_str_clear(tl_str *text) {
    tl_str_truncate(text, 0);
}

/* Makes room for more bytes plus the terminator. */
static void reserve(tl_str *text, size_t more) {
    if (more >= SIZE_MAX / 2 - text->len) out_of_memory();
    const size_t needed = text->len + more + 1;
    if (needed <= text->cap) return;
    size_t cap = text->cap ? text->cap * 2 : 16;
    if (cap < needed) cap = needed;
    char *data = realloc(text->data, cap);
    if (!data) out_of_memory();
    text->data = data;
    text->cap = cap;
}

void tl_str_push(tl_str *text, char ch) {
    reserve(text, 1);
    text->data[text->len++] = ch;
    text->data[text->len] = '\0';
}

void tl_str_append(tl_str *text, tl_sv more) {
    if (!more.len) return;
    reserve(text, more.len);
    memcpy(text->data + text->len, more.data, more.len);
    text->len += more.len;
    text->data[text->len] = '\0';
}

void tl_str_append_c(tl_str *text, const char *more) {
    tl_str_append(text, tl_sv_c(more));
}

void tl_str_appendf(tl_str *text, const char *format, ...) {
    va_list args;
    va_start(args, format);
    va_list again;
    va_copy(again, args);
    const int len = vsnprintf(NULL, 0, format, args);
    va_end(args);
    if (len > 0) {
        reserve(text, (size_t)len);
        vsnprintf(text->data + text->len, (size_t)len + 1, format, again);
        text->len += (size_t)len;
    }
    va_end(again);
}

tl_str tl_str_copy(tl_sv value) {
    tl_str copy = {0};
    tl_str_append(&copy, value);
    return copy;
}

void tl_str_set(tl_str *text, tl_sv value) {
    /* Copy first: value may point into text. */
    tl_str copy = tl_str_copy(value);
    tl_str_free(text);
    *text = copy;
}

void tl_str_append_field(tl_str *text, tl_sv value) {
    tl_str_appendf(text, "%zu:", value.len);
    tl_str_append(text, value);
}

void tl_strs_free(tl_strs *list) {
    for (size_t i = 0; i < list->len; ++i) tl_str_free(&list->items[i]);
    free(list->items);
    *list = (tl_strs){0};
}

void tl_strs_push_owned(tl_strs *list, tl_str value) {
    list->items = tl_grow(list->items, list->len, &list->cap, sizeof *list->items);
    list->items[list->len++] = value;
}

void tl_strs_push(tl_strs *list, tl_sv value) {
    tl_strs_push_owned(list, tl_str_copy(value));
}
