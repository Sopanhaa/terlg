#ifndef TL_LYRICS_JSON_H
#define TL_LYRICS_JSON_H

#include "util/cancel.h"
#include "util/str.h"

typedef enum { TL_JSON_NULL, TL_JSON_BOOLEAN, TL_JSON_NUMBER, TL_JSON_STRING, TL_JSON_ARRAY, TL_JSON_OBJECT } tl_json_kind;

typedef struct tl_json tl_json;
typedef struct tl_json_member tl_json_member;

/* A JSON value that owns everything below it. A zeroed value is null. */
struct tl_json {
    tl_json_kind kind;
    tl_str value; /* string contents, number text, "true" or "false" */
    union {
        tl_json *items;          /* arrays */
        tl_json_member *members; /* objects: sorted by name, names are unique */
    } as;
    size_t len;
    size_t cap;
};

struct tl_json_member {
    tl_str name;
    tl_json value;
    size_t order;
};

#define TL_JSON_MAXIMUM_SIZE ((size_t)8 * 1024 * 1024)

/* Strictly parses a complete document. Oversized, deeply nested, and wrongly
 * encoded documents are rejected. On failure returns false and sets *error. */
bool tl_json_parse(tl_sv text, const tl_cancel *cancel, tl_json *json, tl_str *error);
void tl_json_free(tl_json *json);

/* A member of an object, or NULL. */
const tl_json *tl_json_get(const tl_json *json, const char *name);
/* A string member's contents, or "" when it is missing or not a string. */
tl_sv tl_json_string(const tl_json *json, const char *name);

/* Appends text that is equal exactly for equal values. */
void tl_json_identity(const tl_json *json, tl_str *out);

#endif
