#include "lyrics/lyrics.h"
#include "lyrics/json.h"
#include "lyrics/search.h"
#include "util/monotonic.h"
#include "util/text.h"

#include <math.h>
#include <stdlib.h>

#define REQUEST_TIMEOUT 4.0
#define SEARCH_TIMEOUT 15.0
#define DURATION_TOLERANCE 2.0
#define UNKNOWN_DIFFERENCE (-1.0)
#define SEARCH_URL "https://lrclib.net/api/search?track_name="
#define BUCKET_COUNT 1024
#define NO_RECORD ((size_t)-1)

bool tl_lyrics_available(const tl_lyrics *lyrics) {
    return lyrics->synced.len || lyrics->plain.len;
}

tl_lyrics tl_lyrics_copy(const tl_lyrics *lyrics) {
    tl_lyrics copy = {.message = tl_str_copy(tl_str_sv(&lyrics->message))};
    for (size_t i = 0; i < lyrics->synced.len; ++i)
        tl_timed_lines_push(&copy.synced, lyrics->synced.items[i].time, tl_str_sv(&lyrics->synced.items[i].text));
    for (size_t i = 0; i < lyrics->plain.len; ++i) tl_strs_push(&copy.plain, tl_str_sv(&lyrics->plain.items[i]));
    return copy;
}

void tl_lyrics_free(tl_lyrics *lyrics) {
    tl_timed_lines_free(&lyrics->synced);
    tl_strs_free(&lyrics->plain);
    tl_str_free(&lyrics->message);
}

/* A search result whose title matches one of the searches. */
typedef struct {
    tl_json json;
    bool artist_matches;
    bool usable; /* has lyrics that can be shown */
    tl_str key;
    size_t next; /* next record in the same bucket */
} record;

typedef struct {
    const tl_track *track;
    const tl_cancel *cancel;
    tl_http_get_fn get;
    void *context;
    double deadline;
    tl_queries queries;
    tl_strs *artists; /* artist keys for each query; empty without an artist */
    record *records;
    size_t len;
    size_t cap;
    size_t buckets[BUCKET_COUNT];
    tl_str error;
} search;

static tl_sv record_title(const record *entry) {
    return tl_json_string(&entry->json, "trackName");
}

static tl_sv record_synced(const record *entry) {
    return tl_json_string(&entry->json, "syncedLyrics");
}

static tl_sv record_plain(const record *entry) {
    return tl_json_string(&entry->json, "plainLyrics");
}

static bool is_readable(const record *entry) {
    if (tl_trim(record_plain(entry)).len) return true;
    tl_timed_lines lines = tl_parse_lrc(record_synced(entry));
    const bool readable = lines.len > 0;
    tl_timed_lines_free(&lines);
    return readable;
}

static double duration_difference(const search *state, const record *entry) {
    const double expected = state->track->duration;
    const tl_json *value = tl_json_get(&entry->json, "duration");
    double duration;
    if (!isfinite(expected) || expected <= 0 || !value ||
        (value->kind != TL_JSON_NUMBER && value->kind != TL_JSON_STRING) ||
        !tl_parse_double(tl_trim(tl_str_sv(&value->value)), &duration) || duration <= 0) return UNKNOWN_DIFFERENCE;
    return fabs(duration - expected);
}

/* An unknown duration counts as compatible. */
static bool timing_compatible(const search *state, const record *entry) {
    return duration_difference(state, entry) <= DURATION_TOLERANCE;
}

static bool have_lyrics(const search *state) {
    for (size_t i = 0; i < state->len; ++i) {
        if (state->records[i].usable) return true;
    }
    return false;
}

static bool artist_matches(const search *state, const tl_json *json) {
    const tl_sv title = tl_json_string(json, "trackName");
    tl_strs keys = tl_artist_keys(tl_json_string(json, "artistName"));
    bool matches = false;
    for (size_t i = 0; !matches && keys.len && i < state->queries.len; ++i) {
        const tl_strs *known = &state->artists[i];
        if (!known->len || !tl_title_matches(title, tl_str_sv(&state->queries.items[i].title))) continue;
        for (size_t j = 0; j < known->len; ++j) {
            for (size_t k = 0; k < keys.len; ++k)
                matches = matches || tl_sv_eq(tl_str_sv(&known->items[j]), tl_str_sv(&keys.items[k]));
        }
    }
    tl_strs_free(&keys);
    return matches;
}

/* Names a record so that repeated search results replace each other. */
static tl_str record_key(const tl_json *json) {
    tl_str key = {0};
    const tl_json *id = tl_json_get(json, "id");
    if (id && (id->kind == TL_JSON_STRING || id->kind == TL_JSON_NUMBER || id->kind == TL_JSON_BOOLEAN)) {
        tl_str_append_c(&key, "id:");
        tl_str_append(&key, tl_str_sv(&id->value));
    } else {
        tl_str_append_c(&key, "record:");
        tl_json_identity(json, &key);
    }
    return key;
}

static size_t bucket_of(tl_sv key) {
    uint32_t hash = 2166136261u; /* FNV-1a */
    for (size_t i = 0; i < key.len; ++i) hash = (hash ^ (unsigned char)key.data[i]) * 16777619u;
    return hash % BUCKET_COUNT;
}

/* Takes the contents of json. */
static void add_record(search *state, tl_json *json) {
    record added = {.json = *json, .artist_matches = artist_matches(state, json), .key = record_key(json)};
    *json = (tl_json){0};
    added.usable = is_readable(&added);

    size_t *bucket = &state->buckets[bucket_of(tl_str_sv(&added.key))];
    for (size_t i = *bucket; i != NO_RECORD; i = state->records[i].next) {
        record *existing = &state->records[i];
        if (!tl_sv_eq(tl_str_sv(&existing->key), tl_str_sv(&added.key))) continue;
        added.next = existing->next;
        tl_json_free(&existing->json);
        tl_str_free(&existing->key);
        *existing = added;
        return;
    }
    added.next = *bucket;
    *bucket = state->len;
    state->records = tl_grow(state->records, state->len, &state->cap, sizeof *state->records);
    state->records[state->len++] = added;
}

static tl_str search_url(const search *state, const tl_query *query) {
    const tl_track *track = state->track;
    const tl_sv title = tl_str_sv(&query->title), artist = tl_str_sv(&query->artist);
    tl_str url = {0};
    tl_str_append_c(&url, SEARCH_URL);
    tl_url_encode(&url, title);
    if (artist.len) {
        tl_str_append_c(&url, "&artist_name=");
        tl_url_encode(&url, artist);
    }
    if (track->album.len && tl_sv_eq(title, tl_str_sv(&track->title)) && tl_sv_eq(artist, tl_str_sv(&track->artist))) {
        tl_str_append_c(&url, "&album_name=");
        tl_url_encode(&url, tl_str_sv(&track->album));
    }
    return url;
}

/* Sleeps in short steps. Returns false when cancelled. */
static bool wait_retry(double delay, const tl_cancel *cancel) {
    const double stop = tl_monotonic_seconds() + delay;
    while (!tl_cancelled(cancel)) {
        const double remaining = stop - tl_monotonic_seconds();
        if (remaining <= 0) return true;
        tl_sleep_seconds(fmin(remaining, 0.025));
    }
    return false;
}

static void set_error(search *state, const char *message) {
    tl_str_set(&state->error, tl_sv_c(message));
}

/* Reads one response into results, or sets the search error. Returns whether
 * the request is worth repeating. */
static bool read_response(search *state, const tl_http_response *response, tl_json *results) {
    const int status = response->status;
    tl_str_clear(&state->error);
    if (response->error.len || !status) {
        tl_str_appendf(&state->error, "Could not reach the lyrics service: %s",
                       response->error.len ? tl_str_c(&response->error) : "No HTTP response");
        return true;
    }
    if (status == 404) {
        results->kind = TL_JSON_ARRAY; /* no results */
        return false;
    }
    if (status == 429) {
        set_error(state, "Lyrics service is rate limiting requests. Please wait a little and retry.");
        return false;
    }
    if (status < 200 || status >= 300) {
        tl_str_appendf(&state->error, "Lyrics service returned HTTP %d.", status);
        return status == 500 || status == 502 || status == 503 || status == 504;
    }
    tl_str reason = {0};
    if (!tl_json_parse(tl_str_sv(&response->body), state->cancel, results, &reason))
        tl_str_appendf(&state->error, "Could not read the lyrics service response: %s", tl_str_c(&reason));
    tl_str_free(&reason);
    return false;
}

/* Runs one query with retries. Problems are left in state->error. */
static void request(search *state, const tl_query *query, tl_json *results) {
    static const char timed_out[] = "Lyrics search timed out. Please try again.";
    tl_str url = search_url(state, query);
    for (int attempt = 0; attempt < 3 && !tl_cancelled(state->cancel); ++attempt) {
        double remaining = state->deadline - tl_monotonic_seconds();
        if (remaining <= 0) {
            set_error(state, timed_out);
            break;
        }
        tl_http_response response =
            state->get(state->context, tl_str_c(&url), fmin(REQUEST_TIMEOUT, remaining), state->cancel);
        const bool retry = !tl_cancelled(state->cancel) && read_response(state, &response, results);
        tl_http_response_free(&response);
        if (!retry || attempt == 2 || have_lyrics(state)) break;
        remaining = state->deadline - tl_monotonic_seconds();
        if (remaining <= 0) {
            set_error(state, timed_out);
            break;
        }
        if (!wait_retry(fmin(0.5 * (1 << attempt), remaining), state->cancel)) break;
    }
    tl_str_free(&url);
}

/* Whether the records are good enough to stop after this query. */
static bool is_satisfied(const search *state, const tl_query *query) {
    for (size_t i = 0; i < state->len; ++i) {
        const record *entry = &state->records[i];
        if (!entry->usable || !timing_compatible(state, entry)) continue;
        if (!query->artist.len) return true;
        if (entry->artist_matches && tl_same_words(record_title(entry), tl_str_sv(&query->title))) return true;
    }
    return false;
}

/* Runs the queries in order until the results are good, or there is an error. */
static void run_queries(search *state) {
    bool done = false;
    for (size_t i = 0; !done && i < state->queries.len && !tl_cancelled(state->cancel); ++i) {
        const tl_query *query = &state->queries.items[i];
        tl_json results = {0};
        request(state, query, &results);
        done = state->error.len > 0;
        if (!done && results.kind == TL_JSON_ARRAY) {
            for (size_t j = 0; j < results.len && !tl_cancelled(state->cancel); ++j) {
                tl_json *item = &results.as.items[j];
                if (item->kind == TL_JSON_OBJECT &&
                    tl_title_matches(tl_json_string(item, "trackName"), tl_str_sv(&query->title)))
                    add_record(state, item);
            }
            done = is_satisfied(state, query);
        }
        tl_json_free(&results);
    }
}

static bool exact_title(const search *state, const record *entry) {
    for (size_t i = 0; i < state->queries.len; ++i) {
        if (tl_same_words(record_title(entry), tl_str_sv(&state->queries.items[i].title))) return true;
    }
    return false;
}

/* Properties compared in this order; larger is better. */
enum { RANK_USABLE, RANK_NAMES, RANK_DURATION, RANK_TIMED, RANK_CLOSENESS, RANK_ALBUM, RANK_SYNCED, RANK_COUNT };

static void rank_record(const search *state, const record *entry, double rank[RANK_COUNT]) {
    const double difference = duration_difference(state, entry);
    const bool known = difference >= 0, compatible = known && difference <= DURATION_TOLERANCE;
    const bool synced = record_synced(entry).len > 0;
    const tl_sv album = tl_str_sv(&state->track->album);
    bool same_album = false;
    if (album.len) {
        tl_str left = tl_fold(tl_json_string(&entry->json, "albumName"), false), right = tl_fold(album, false);
        same_album = tl_sv_eq(tl_str_sv(&left), tl_str_sv(&right));
        tl_str_free(&left);
        tl_str_free(&right);
    }
    rank[RANK_USABLE] = entry->usable;
    rank[RANK_NAMES] = (exact_title(state, entry) ? 2 : 0) + (entry->artist_matches ? 4 : 0);
    rank[RANK_DURATION] = !known ? 0 : compatible ? 1 : -1;
    rank[RANK_TIMED] = compatible && synced;
    rank[RANK_CLOSENESS] = known ? -difference : 0;
    rank[RANK_ALBUM] = same_album;
    rank[RANK_SYNCED] = synced;
}

/* The first of the highest ranked records. */
static const record *best_record(const search *state) {
    size_t best = 0;
    double highest[RANK_COUNT], rank[RANK_COUNT];
    rank_record(state, &state->records[0], highest);
    for (size_t i = 1; i < state->len; ++i) {
        rank_record(state, &state->records[i], rank);
        int property = 0;
        while (property < RANK_COUNT && rank[property] == highest[property]) ++property;
        if (property == RANK_COUNT || rank[property] < highest[property]) continue;
        best = i;
        for (int j = 0; j < RANK_COUNT; ++j) highest[j] = rank[j];
    }
    return &state->records[best];
}

/* Uses timing only when it certainly belongs to this recording. */
static void extract_lyrics(const search *state, const record *entry, tl_lyrics *lyrics) {
    tl_timed_lines synced = tl_parse_lrc(record_synced(entry));
    if (synced.len && entry->artist_matches && exact_title(state, entry) && timing_compatible(state, entry)) {
        lyrics->synced = synced;
        return;
    }
    lyrics->plain = tl_split_lines(tl_trim(record_plain(entry)));
    if (!lyrics->plain.len) {
        tl_str text = {0};
        for (size_t i = 0; i < synced.len; ++i) {
            if (text.len) tl_str_push(&text, '\n');
            tl_str_append(&text, tl_str_sv(&synced.items[i].text));
        }
        tl_strs_free(&lyrics->plain);
        lyrics->plain = tl_split_lines(tl_trim(tl_str_sv(&text)));
        tl_str_free(&text);
    }
    tl_timed_lines_free(&synced);
    if (!lyrics->plain.len) tl_str_append_c(&lyrics->message, "This match does not include readable lyrics.");
}

tl_lyrics tl_fetch_lyrics(const tl_track *track, const tl_cancel *cancel, tl_http_get_fn get, void *context) {
    search state = {
        .track = track, .cancel = cancel, .get = get ? get : tl_http_get, .context = context,
        .deadline = tl_monotonic_seconds() + SEARCH_TIMEOUT, .queries = tl_search_candidates(track),
    };
    state.artists = tl_alloc_zeroed(state.queries.len, sizeof *state.artists);
    for (size_t i = 0; i < state.queries.len; ++i)
        state.artists[i] = tl_artist_keys(tl_str_sv(&state.queries.items[i].artist));
    for (size_t i = 0; i < BUCKET_COUNT; ++i) state.buckets[i] = NO_RECORD;

    tl_lyrics lyrics = {0};
    run_queries(&state);
    if (tl_cancelled(cancel)) {
        /* The caller no longer wants a result. */
    } else if (state.error.len && !have_lyrics(&state)) {
        tl_str_set(&lyrics.message, tl_str_sv(&state.error));
    } else if (!state.len) {
        tl_str_append_c(&lyrics.message, "Lyrics were not found.");
    } else {
        extract_lyrics(&state, best_record(&state), &lyrics);
    }

    for (size_t i = 0; i < state.len; ++i) {
        tl_json_free(&state.records[i].json);
        tl_str_free(&state.records[i].key);
    }
    free(state.records);
    for (size_t i = 0; i < state.queries.len; ++i) tl_strs_free(&state.artists[i]);
    free(state.artists);
    tl_queries_free(&state.queries);
    tl_str_free(&state.error);
    return lyrics;
}
