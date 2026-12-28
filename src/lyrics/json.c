#include "lyrics/json.h"
#include "util/text.h"

#include <stdlib.h>

#define MAXIMUM_DEPTH 64
#define MAXIMUM_NODES 200000

typedef struct {
    tl_sv text;
    size_t offset;
    size_t nodes;
    const tl_cancel *cancel;
    tl_str *error;
} reader;

/* All parsing functions return false after recording an error. */
static bool fail_with(reader *in, const char *message) {
    tl_str_set(in->error, tl_sv_c(message));
    return false;
}

static bool fail(reader *in) {
    tl_str_clear(in->error);
    tl_str_appendf(in->error, "Invalid JSON response at byte %zu", in->offset);
    return false;
}

static bool check_cancel(reader *in) {
    return !tl_cancelled(in->cancel) || fail_with(in, "Lyrics search cancelled");
}

static bool at_end(const reader *in) {
    return in->offset >= in->text.len;
}

/* The next byte, or NUL at the end; NUL never starts a valid token. */
static char peek(const reader *in) {
    return at_end(in) ? '\0' : in->text.data[in->offset];
}

static void skip_whitespace(reader *in) {
    while (!at_end(in)) {
        const char ch = peek(in);
        if (ch != ' ' && ch != '\r' && ch != '\n' && ch != '\t') break;
        ++in->offset;
    }
}

static bool take(reader *in, char ch) {
    skip_whitespace(in);
    if (at_end(in) || peek(in) != ch) return false;
    ++in->offset;
    return true;
}

static bool read_hex4(reader *in, uint32_t *code) {
    if (in->text.len - in->offset < 4) return fail(in);
    *code = 0;
    for (int i = 0; i < 4; ++i) {
        const char c = in->text.data[in->offset++];
        uint32_t digit;
        if (c >= '0' && c <= '9') digit = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') digit = (uint32_t)(c - 'a') + 10;
        else if (c >= 'A' && c <= 'F') digit = (uint32_t)(c - 'A') + 10;
        else return fail(in);
        *code = *code * 16 + digit;
    }
    return true;
}

static bool read_unicode_escape(reader *in, tl_str *out) {
    uint32_t code;
    if (!read_hex4(in, &code)) return false;
    if (code >= 0xd800 && code <= 0xdbff) {
        uint32_t low;
        if (!tl_sv_at(in->text, in->offset, "\\u")) return fail(in);
        in->offset += 2;
        if (!read_hex4(in, &low)) return false;
        if (low < 0xdc00 || low > 0xdfff) return fail(in);
        code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
    } else if (code >= 0xdc00 && code <= 0xdfff) {
        return fail(in);
    }
    tl_append_utf8(out, code);
    return true;
}

static bool read_escape(reader *in, tl_str *out) {
    if (at_end(in)) return fail(in);
    const char escaped = in->text.data[in->offset++];
    switch (escaped) {
    case '"':
    case '\\':
    case '/': tl_str_push(out, escaped); return true;
    case 'b': tl_str_push(out, '\b'); return true;
    case 'f': tl_str_push(out, '\f'); return true;
    case 'n': tl_str_push(out, '\n'); return true;
    case 'r': tl_str_push(out, '\r'); return true;
    case 't': tl_str_push(out, '\t'); return true;
    case 'u': return read_unicode_escape(in, out);
    default: return fail(in);
    }
}

/* Appends to out, which the caller owns even on failure. */
static bool read_string(reader *in, tl_str *out) {
    if (!take(in, '"')) return fail(in);
    while (!at_end(in)) {
        if (in->offset % 4096 == 0 && !check_cancel(in)) return false;
        const unsigned char c = (unsigned char)peek(in);
        if (c >= 0x80) {
            uint32_t code;
            const char *message;
            if (!tl_read_utf8(in->text, &in->offset, &code, &message)) return fail_with(in, message);
            tl_append_utf8(out, code);
            continue;
        }
        ++in->offset;
        if (c == '"') return true;
        if (c < 0x20) return fail(in);
        if (c != '\\') tl_str_push(out, (char)c);
        else if (!read_escape(in, out)) return false;
    }
    return fail(in);
}

static bool skip_digits(reader *in) {
    const size_t first = in->offset;
    while (peek(in) >= '0' && peek(in) <= '9') ++in->offset;
    return in->offset > first;
}

static bool read_number(reader *in, tl_json *json) {
    const size_t begin = in->offset;
    if (peek(in) == '-') ++in->offset;
    if (peek(in) == '0') ++in->offset;
    else if (!skip_digits(in)) return fail(in);
    if (peek(in) == '.') {
        ++in->offset;
        if (!skip_digits(in)) return fail(in);
    }
    if (peek(in) == 'e' || peek(in) == 'E') {
        ++in->offset;
        if (peek(in) == '+' || peek(in) == '-') ++in->offset;
        if (!skip_digits(in)) return fail(in);
    }
    json->kind = TL_JSON_NUMBER;
    json->value = tl_str_copy(tl_sv_sub(in->text, begin, in->offset - begin));
    return true;
}

static int compare_members(const void *left, const void *right) {
    const tl_json_member *a = left, *b = right;
    const int order = tl_sv_compare(tl_str_sv(&a->name), tl_str_sv(&b->name));
    return order ? order : (a->order > b->order) - (a->order < b->order);
}

/* Sorts members for lookup. The last of several equal names wins. */
static void sort_members(tl_json *json) {
    if (!json->len) return;
    tl_json_member *members = json->as.members;
    qsort(members, json->len, sizeof *members, compare_members);
    size_t kept = 0;
    for (size_t i = 0; i < json->len; ++i) {
        if (i + 1 < json->len && tl_sv_eq(tl_str_sv(&members[i].name), tl_str_sv(&members[i + 1].name))) {
            tl_str_free(&members[i].name);
            tl_json_free(&members[i].value);
        } else {
            members[kept++] = members[i];
        }
    }
    json->len = kept;
}

static bool read_value(reader *in, unsigned depth, tl_json *json);

/* Each child is added before it is parsed, so its parent always owns it. */
static bool read_array(reader *in, unsigned depth, tl_json *json) {
    json->kind = TL_JSON_ARRAY;
    if (take(in, ']')) return true;
    do {
        json->as.items = tl_grow(json->as.items, json->len, &json->cap, sizeof *json->as.items);
        tl_json *item = &json->as.items[json->len++];
        *item = (tl_json){0};
        if (!read_value(in, depth + 1, item)) return false;
    } while (take(in, ','));
    return take(in, ']') || fail(in);
}

static bool read_object(reader *in, unsigned depth, tl_json *json) {
    json->kind = TL_JSON_OBJECT;
    if (take(in, '}')) return true;
    do {
        json->as.members = tl_grow(json->as.members, json->len, &json->cap, sizeof *json->as.members);
        tl_json_member *member = &json->as.members[json->len];
        *member = (tl_json_member){.order = json->len};
        ++json->len;
        if (!read_string(in, &member->name)) return false;
        if (!take(in, ':')) return fail(in);
        if (!read_value(in, depth + 1, &member->value)) return false;
    } while (take(in, ','));
    if (!take(in, '}')) return fail(in);
    sort_members(json);
    return true;
}

static bool read_value(reader *in, unsigned depth, tl_json *json) {
    if (depth > MAXIMUM_DEPTH || ++in->nodes > MAXIMUM_NODES)
        return fail_with(in, "JSON response exceeds complexity limit");
    if (in->nodes % 256 == 0 && !check_cancel(in)) return false;
    skip_whitespace(in);
    if (at_end(in)) return fail(in);
    if (peek(in) == '"') {
        json->kind = TL_JSON_STRING;
        return read_string(in, &json->value);
    }
    if (take(in, '[')) return read_array(in, depth, json);
    if (take(in, '{')) return read_object(in, depth, json);
    if (tl_sv_at(in->text, in->offset, "null")) {
        in->offset += 4;
        return true;
    }
    const bool is_true = tl_sv_at(in->text, in->offset, "true");
    if (is_true || tl_sv_at(in->text, in->offset, "false")) {
        json->kind = TL_JSON_BOOLEAN;
        tl_str_append_c(&json->value, is_true ? "true" : "false");
        in->offset += json->value.len;
        return true;
    }
    return read_number(in, json);
}

bool tl_json_parse(tl_sv text, const tl_cancel *cancel, tl_json *json, tl_str *error) {
    *json = (tl_json){0};
    reader in = {.text = text, .cancel = cancel, .error = error};
    if (text.len > TL_JSON_MAXIMUM_SIZE) return fail_with(&in, "Lyrics response exceeds size limit");
    bool valid = read_value(&in, 0, json);
    if (valid) {
        skip_whitespace(&in);
        valid = at_end(&in) || fail(&in);
    }
    if (!valid) tl_json_free(json);
    return valid;
}

void tl_json_free(tl_json *json) {
    tl_str_free(&json->value);
    if (json->kind == TL_JSON_ARRAY) {
        for (size_t i = 0; i < json->len; ++i) tl_json_free(&json->as.items[i]);
        free(json->as.items);
    } else if (json->kind == TL_JSON_OBJECT) {
        for (size_t i = 0; i < json->len; ++i) {
            tl_str_free(&json->as.members[i].name);
            tl_json_free(&json->as.members[i].value);
        }
        free(json->as.members);
    }
    *json = (tl_json){0};
}

const tl_json *tl_json_get(const tl_json *json, const char *name) {
    if (json->kind != TL_JSON_OBJECT) return NULL;
    size_t low = 0, high = json->len;
    while (low < high) {
        const size_t middle = low + (high - low) / 2;
        const tl_json_member *member = &json->as.members[middle];
        const int order = tl_sv_compare(tl_str_sv(&member->name), tl_sv_c(name));
        if (!order) return &member->value;
        if (order < 0) low = middle + 1;
        else high = middle;
    }
    return NULL;
}

tl_sv tl_json_string(const tl_json *json, const char *name) {
    const tl_json *entry = tl_json_get(json, name);
    return entry && entry->kind == TL_JSON_STRING ? tl_str_sv(&entry->value) : tl_sv_n("", 0);
}

void tl_json_identity(const tl_json *json, tl_str *out) {
    /* Kinds, counts and length prefixes keep different values distinct. */
    tl_str_appendf(out, "%d:%zu:", (int)json->kind, json->len);
    tl_str_append_field(out, tl_str_sv(&json->value));
    if (json->kind == TL_JSON_ARRAY) {
        for (size_t i = 0; i < json->len; ++i) tl_json_identity(&json->as.items[i], out);
    } else if (json->kind == TL_JSON_OBJECT) {
        for (size_t i = 0; i < json->len; ++i) {
            tl_str_append_field(out, tl_str_sv(&json->as.members[i].name));
            tl_json_identity(&json->as.members[i].value, out);
        }
    }
}
