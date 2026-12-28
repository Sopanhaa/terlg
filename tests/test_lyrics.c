#include "lyrics/json.h"
#include "lyrics/lyrics.h"
#include "lyrics/search.h"
#include "test.h"
#include "util/monotonic.h"

#include <locale.h>
#include <math.h>
#include <pthread.h>
#include <string.h>

#define EXACT "[{\"id\":1,\"trackName\":\"Song\",\"artistName\":\"Artist\",\"syncedLyrics\":\"[00:01.00]First line\"}]"
#define COVER_TITLE "Habits - Vintage 1930's Jazz Tove Lo Cover ft. Haley Reinhart"

/* A scripted answer. The last answer of a script repeats. */
typedef struct {
    int status;
    const char *body;
    const char *error;
} answer;

typedef struct {
    const answer *answers;
    int count;
    int calls;
    tl_strs urls;
    tl_cancel *cancel; /* cancelled during the first request, if set */
} server;

static tl_http_response respond(void *context, const char *url, double timeout, const tl_cancel *cancel) {
    (void)cancel;
    server *state = context;
    CHECK(timeout > 0 && timeout <= 4, "request timeout must respect request/search limits");
    const int index = state->calls < state->count ? state->calls : state->count - 1;
    ++state->calls;
    tl_strs_push(&state->urls, tl_sv_c(url));
    tl_cancel_set(state->cancel, true);
    const answer *reply = &state->answers[index];
    tl_http_response response = {.status = reply->status};
    if (reply->body) tl_str_append_c(&response.body, reply->body);
    if (reply->error) tl_str_append_c(&response.error, reply->error);
    return response;
}

static tl_track make_track(const char *title, const char *artist, const char *album, double duration) {
    return (tl_track){.title = tl_str_copy(tl_sv_c(title)), .artist = tl_str_copy(tl_sv_c(artist)),
                      .album = tl_str_copy(tl_sv_c(album)), .duration = duration};
}

/* Fetches with scripted answers. calls and urls may be NULL. */
static tl_lyrics fetch_track(const char *title, const char *artist, const char *album, double duration,
                             const answer *answers, int count, int *calls, tl_strs *urls) {
    tl_track track = make_track(title, artist, album, duration);
    server state = {.answers = answers, .count = count};
    tl_lyrics lyrics = tl_fetch_lyrics(&track, NULL, respond, &state);
    if (calls) *calls = state.calls;
    if (urls) *urls = state.urls;
    else tl_strs_free(&state.urls);
    tl_track_free(&track);
    return lyrics;
}

static tl_lyrics fetch_body(const char *body, double duration) {
    return fetch_track("Song", "Artist", "", duration, &(answer){200, body, NULL}, 1, NULL, NULL);
}

/* These free the lyrics they check. */
static void expect_synced(tl_lyrics lyrics, double time, const char *text, const char *message) {
    CHECK(lyrics.synced.len == 1 && !lyrics.plain.len && fabs(lyrics.synced.items[0].time - time) < 1e-9 &&
              tl_sv_eq_c(tl_str_sv(&lyrics.synced.items[0].text), text), message);
    tl_lyrics_free(&lyrics);
}

static void expect_plain(tl_lyrics lyrics, const char *lines, const char *message) {
    tl_str joined = {0};
    for (size_t i = 0; i < lyrics.plain.len; ++i) {
        if (i) tl_str_push(&joined, '|');
        tl_str_append(&joined, tl_str_sv(&lyrics.plain.items[i]));
    }
    CHECK(!lyrics.synced.len && take_equals(joined, tl_sv_c(lines)), message);
    tl_lyrics_free(&lyrics);
}

static void expect_message(tl_lyrics lyrics, const char *text, const char *message) {
    CHECK(!tl_lyrics_available(&lyrics) && contains(&lyrics.message, text), message);
    tl_lyrics_free(&lyrics);
}

static bool line_is(const tl_timed_lines *lines, size_t index, double time, const char *text) {
    return fabs(lines->items[index].time - time) < 1e-9 && tl_sv_eq_c(tl_str_sv(&lines->items[index].text), text);
}

static void test_lrc(void) {
    tl_timed_lines lines = tl_parse_lrc(LIT("metadata\r\n[00:02.5]Later\n[00:01.001][00:03.00]Repeated\n[ar:Artist]\n[00:04.999]  Last  "));
    CHECK(lines.len == 4, "LRC repeats, metadata and CRLF");
    CHECK(line_is(&lines, 0, 1.001, "Repeated") && line_is(&lines, 1, 2.5, "Later") && line_is(&lines, 2, 3, "Repeated") &&
              line_is(&lines, 3, 4.999, "Last"), "LRC precision, order and trim");
    CHECK(tl_active_line(&lines, 1) == -1 && tl_active_line(&lines, 2.5) == 1 && tl_active_line(&lines, 1e308) == 3 &&
              tl_active_line(&(tl_timed_lines){0}, 100) == -1, "active line boundaries");
    tl_timed_lines_free(&lines);

    lines = tl_parse_lrc(LIT("[00:01]Zebra\n[00:01]Alpha\n[00:02]Later"));
    CHECK(lines.len == 3 && line_is(&lines, 0, 1, "Zebra") && line_is(&lines, 1, 1, "Alpha"), "equal timestamps preserve their original order");
    CHECK(tl_active_line(&lines, 1) == 1, "active line includes all equal timestamps");
    tl_timed_lines_free(&lines);

    lines = tl_parse_lrc(LIT("[[1:02]a[00:03.12]b"));
    CHECK(lines.len == 2 && line_is(&lines, 0, 3.12, "[ab") && line_is(&lines, 1, 62, "[ab"), "tags inside a line");
    tl_timed_lines_free(&lines);

    lines = tl_parse_lrc(LIT("[000:01]bad\n[00:01.1234]bad\n[00:1]bad\n[00:01.]bad\n[00:01"));
    CHECK(!lines.len, "malformed tags ignored");

    tl_str text = {0};
    for (int i = 0; i < 1025; ++i) tl_str_append_c(&text, "[00:01]");
    tl_str_append_c(&text, "Repeating lyrics");
    lines = tl_parse_lrc(tl_str_sv(&text));
    CHECK(!lines.len, "LRC timestamp expansion per line is bounded");
    tl_str_clear(&text);
    for (int i = 0; i < 32; ++i) tl_str_append_c(&text, "[00:01]");
    for (int i = 0; i < 600000; ++i) tl_str_push(&text, 'x');
    lines = tl_parse_lrc(tl_str_sv(&text));
    CHECK(!lines.len, "LRC total expanded lyric bytes are bounded");
    tl_str_free(&text);
}

static bool query_is(const tl_queries *queries, size_t index, const char *title, const char *artist) {
    return index < queries->len && tl_sv_eq_c(tl_str_sv(&queries->items[index].title), title) &&
           tl_sv_eq_c(tl_str_sv(&queries->items[index].artist), artist);
}

static void first_query(const char *title, const char *artist, const char *song, const char *performer, const char *message) {
    tl_track track = make_track(title, artist, "", 0);
    tl_queries queries = tl_search_candidates(&track);
    CHECK(query_is(&queries, 0, song, performer), message);
    tl_queries_free(&queries);
    tl_track_free(&track);
}

static void test_candidates(void) {
    tl_track track = make_track(COVER_TITLE, "PostmodernJukebox", "", 0);
    tl_queries queries = tl_search_candidates(&track);
    CHECK(queries.len == 4, "cover avoids noisy description queries");
    CHECK(query_is(&queries, 0, "Habits", "PostmodernJukebox"), "cover song query first");
    CHECK(query_is(&queries, 1, "Habits", "Postmodern Jukebox") && query_is(&queries, 2, "Habits", ""), "channel spacing before title fallback");
    tl_queries_free(&queries);
    tl_track_free(&track);

    first_query("Artist // Song (Official Audio) \u2013 Uploader", "Channel", "Song", "Artist", "double slash video metadata");
    first_query("She & him - I Thought I Saw Your Face Today (Official Lyric Video) \u2013 SheandHimOfficial", "",
                "I Thought I Saw Your Face Today", "She & him", "video qualifier stripped");
    first_query("Song - Part Two", "Artist", "Song - Part Two", "Artist", "ordinary dashed song preserves metadata");
    first_query("Artist - Song - Acoustic Cover", "Uploader", "Song", "Artist", "artist-first cover metadata");
    first_query("Song (unclosed", "Artist", "Song (unclosed", "Artist", "unclosed bracket is kept");
    first_query(")", "Artist", ")", "Artist", "single bracket title");
}

static void test_exact_and_query_encoding(void) {
    int calls;
    tl_strs urls;
    tl_lyrics lyrics = fetch_track("Song & /?+", "Artist", "An Album", 0,
        &(answer){200, "[{\"trackName\":\"Song & /?+\",\"artistName\":\"Artist\",\"syncedLyrics\":\"[00:01]First\"}]", NULL}, 1, &calls, &urls);
    CHECK(calls == 1 && contains(&urls.items[0], "track_name=Song+%26+%2F%3F%2B"), "query percent encoding");
    CHECK(contains(&urls.items[0], "&artist_name=Artist&album_name=An+Album"), "reliable album filter");
    expect_synced(lyrics, 1, "First", "exact match returns sync in one request");
    tl_strs_free(&urls);
    expect_synced(fetch_body("[{\"trackName\":\"Song\",\"artistName\":\"Artist\"},{\"trackName\":\"Song\",\"artistName\":\"Artist\",\"syncedLyrics\":\"[00:01]Readable\"}]", 0),
                  1, "Readable", "ID-less empty duplicate does not hide readable record");
    expect_synced(fetch_body("[{\"id\":1,\"trackName\":\"Song\",\"artistName\":\"Artist\",\"plainLyrics\":\"Old\"}," 
                             "{\"id\":1,\"trackName\":\"Song\",\"artistName\":\"Artist\",\"syncedLyrics\":\"[00:01]New\"}]", 0),
                  1, "New", "a repeated ID replaces the earlier record");
}

static void test_cover_and_plain_fallbacks(void) {
    int calls;
    tl_strs urls;
    const answer spaced[] = {{200, "[]", NULL},
        {200, "[{\"trackName\":\"Habits\",\"artistName\":\"Postmodern Jukebox\",\"syncedLyrics\":\"[00:02]Cover line\"}]", NULL}};
    tl_lyrics lyrics = fetch_track(COVER_TITLE, "PostmodernJukebox", "YouTube uploads", 0, spaced, 2, &calls, &urls);
    for (size_t i = 0; i < urls.len; ++i)
        CHECK(contains(&urls.items[i], "track_name=Habits") && !contains(&urls.items[i], "album_name"), "derived title omits album");
    CHECK(calls == 2, "spaced uploader found in two requests");
    expect_synced(lyrics, 2, "Cover line", "spaced uploader sync");
    tl_strs_free(&urls);

    const answer title_only[] = {{200, "[]", NULL}, {200, "[]", NULL},
        {200, "[{\"trackName\":\"Habits (Stay High)\",\"artistName\":\"Tove Lo\",\"syncedLyrics\":\"[00:01]Original timing\",\"plainLyrics\":\"First verse\\n\\nSecond verse\"}]", NULL}};
    lyrics = fetch_track(COVER_TITLE, "PostmodernJukebox", "", 0, title_only, 3, &calls, NULL);
    CHECK(calls == 3, "title-only query is the third request");
    expect_plain(lyrics, "First verse||Second verse", "title-only subtitle fallback retains verses without unrelated timing");

    expect_plain(fetch_body("[{\"trackName\":\"Song\",\"artistName\":\"Other Artist\",\"syncedLyrics\":\"[00:01]First\\n[00:02]Second\"}]", 0),
                 "First|Second", "derive readable fallback from other artist LRC");
    expect_message(fetch_body("[{\"trackName\":\"Bad Song\",\"artistName\":\"Artist\",\"plainLyrics\":\"Unrelated\"}]", 0),
                   "Lyrics were not found.", "reject keyword-only title match");
    expect_message(fetch_body("[{\"trackName\":\"Song\",\"artistName\":\"Artist\"}]", 0),
                   "does not include readable lyrics", "match without lyrics");
    expect_plain(fetch_body("[{\"trackName\":\"Song\",\"artistName\":\"Artist Tribute Band\",\"syncedLyrics\":\"[00:01]Tribute\"}]", 0),
                 "Tribute", "reject keyword-only artist sync");

    const answer live[] = {{200, "[{\"id\":1,\"trackName\":\"Song (Live)\",\"artistName\":\"Artist\",\"syncedLyrics\":\"[00:01]Live\"}]", NULL}, {200, EXACT, NULL}};
    /* The repeated ID would replace the live record, so use another one. */
    const answer later[] = {live[0], {200, "[{\"id\":2,\"trackName\":\"Song\",\"artistName\":\"Artist\",\"syncedLyrics\":\"[00:01]First line\"}]", NULL}};
    expect_synced(fetch_track("Song", "Artist", "", 0, live, 2, &calls, NULL), 1, "First line", "later exact title replaces live subtitle");
    CHECK(calls == 2, "live subtitle does not stop the search");
    expect_synced(fetch_track("Song", "Artist", "", 0, later, 2, NULL, NULL), 1, "First line", "later exact title beats same-artist live subtitle");
    expect_synced(fetch_track(COVER_TITLE, "PostmodernJukebox", "", 0,
        &(answer){200, "[{\"trackName\":\"Habits\",\"artistName\":\"Scott Bradlee's Postmodern Jukebox\",\"syncedLyrics\":\"[00:07]Cover\"}]", NULL}, 1, NULL, NULL),
        7, "Cover", "band owner prefix matches uploader");
}

static void test_ranking(void) {
    expect_plain(fetch_body("[{\"id\":1,\"trackName\":\"Song\",\"artistName\":\"Artist\",\"duration\":180,\"syncedLyrics\":\"not lrc\"},"
                            "{\"id\":2,\"trackName\":\"Song\",\"artistName\":\"Artist\",\"duration\":181,\"plainLyrics\":\"Readable recovery\"}]", 180),
                 "Readable recovery", "an unreadable timed record must not outrank readable lyrics");
    int calls;
    const answer invalid[] = {{200, "[{\"trackName\":\"Song\",\"artistName\":\"Artist\",\"duration\":180,\"syncedLyrics\":\"not lrc\"}]", NULL}, {200, EXACT, NULL}};
    expect_synced(fetch_track("Song", "Artist", "", 180, invalid, 2, &calls, NULL), 1, "First line", "invalid timed response continues");
    CHECK(calls == 2, "an invalid timed response must not stop fallback searches");
    expect_synced(fetch_track("Song", "Artist", "Video album", 180,
        &(answer){200, "[{\"id\":1,\"trackName\":\"Song\",\"artistName\":\"Artist\",\"albumName\":\"Video album\",\"duration\":240,\"syncedLyrics\":\"[00:10]Wrong arrangement\"},"
                       "{\"id\":2,\"trackName\":\"Song\",\"artistName\":\"Artist\",\"duration\":180.5,\"syncedLyrics\":\"[00:02]Right arrangement\"}]", NULL}, 1, NULL, NULL),
        2, "Right arrangement", "duration beats album match");
    expect_synced(fetch_track("Song", "Artist", "Album", 0,
        &(answer){200, "[{\"id\":1,\"trackName\":\"Song\",\"artistName\":\"Artist\",\"syncedLyrics\":\"[00:01]Other album\"},"
                       "{\"id\":2,\"trackName\":\"Song\",\"artistName\":\"Artist\",\"albumName\":\"ALBUM\",\"syncedLyrics\":\"[00:02]Same album\"}]", NULL}, 1, NULL, NULL),
        2, "Same album", "album breaks ties");
    expect_synced(fetch_body("[{\"id\":1,\"trackName\":\"Song\",\"artistName\":\"Artist\",\"syncedLyrics\":\"[00:01]First\"},"
                             "{\"id\":2,\"trackName\":\"Song\",\"artistName\":\"Artist\",\"syncedLyrics\":\"[00:02]Second\"}]", 0),
                  1, "First", "the first of equal records wins");
    expect_synced(fetch_body("[{\"trackName\":\"Song\",\"artistName\":\"Artist\",\"duration\":180,\"plainLyrics\":\"Untimed duplicate\"},"
                             "{\"trackName\":\"Song\",\"artistName\":\"Artist\",\"duration\":181,\"syncedLyrics\":\"[00:02]Timed\"}]", 180),
                  2, "Timed", "timed within tolerance beats untimed duplicate");
    expect_synced(fetch_body("[{\"trackName\":\"Song\",\"artistName\":\"Other\",\"duration\":180,\"syncedLyrics\":\"[00:01]Other\"},"
                             "{\"trackName\":\"Song\",\"artistName\":\"Artist\",\"duration\":181,\"syncedLyrics\":\"[00:03]Expected\"}]", 180),
                  3, "Expected", "duration cannot override performer");
    expect_synced(fetch_body("[{\"trackName\":\"Song\",\"artistName\":\"Artist\",\"duration\":240,\"syncedLyrics\":\"[00:10]Wrong\"},"
                             "{\"trackName\":\"Song\",\"artistName\":\"Artist\",\"duration\":\"nan\",\"syncedLyrics\":\"[00:02]Unknown\"}]", 180),
                  2, "Unknown", "unknown duration beats known mismatch");
    expect_plain(fetch_body("[{\"trackName\":\"Song\",\"artistName\":\"Artist\",\"duration\":240,\"syncedLyrics\":\"[00:10]Wrong arrangement\"}]", 180),
                 "Wrong arrangement", "known timing mismatches fall back to unsynchronized lyrics");
    const answer mismatch[] = {{200, "[{\"id\":1,\"trackName\":\"Song\",\"artistName\":\"Artist\",\"duration\":240,\"syncedLyrics\":\"[00:10]Wrong\"}]", NULL},
                               {200, "[{\"id\":2,\"trackName\":\"Song\",\"artistName\":\"Artist\",\"duration\":180,\"syncedLyrics\":\"[00:02]Right\"}]", NULL}};
    expect_synced(fetch_track("Song", "Artist", "", 180, mismatch, 2, &calls, NULL), 2, "Right", "mismatched duration continues fallbacks");
    CHECK(calls == 2, "mismatched duration needs a second request");
}

static void test_json_and_unicode(void) {
    expect_synced(fetch_track("S\u00f3ng", "\u00e1rtist", "", 0,
        &(answer){200, "[{\"trackName\":\"S\\u00f3ng\",\"artistName\":\"\\u00c1RTIST\",\"syncedLyrics\":\"[00:01]\\u1781\\u17d2\\u1798\\u17c2\\u179a \\ud83c\\udfb5 \\/ \\\" \\\\ \\t\"}]", NULL}, 1, NULL, NULL),
        1, "\u1781\u17d2\u1798\u17c2\u179a \U0001f3b5 / \" \\", "Unicode escapes, surrogate pair and JSON escapes");
    expect_plain(fetch_track("STRASSE", "Artist", "", 0, &(answer){200, "[{\"trackName\":\"Stra\\u00dfe\",\"artistName\":\"Artist\",\"plainLyrics\":\"Unicode casefold\"}]", NULL}, 1, NULL, NULL),
                 "Unicode casefold", "Unicode case-fold expansion");
    const char *const malformed[] = {"[", "[{\"trackName\":\"Song\",\"plainLyrics\":\"\\ud800\"}]", "[{\"x\":01}]", "[{\"x\":1e}]", "[] trailing",
        "[{\"plainLyrics\":\"\xff\"}]", "", "[1,]", "{\"a\" 1}", "[\"\\x\"]", "[\"\\u12", "-", "[tru]", "[\"a\nb\"]", "{\"a\":[{\"b\":\"c\"},}"};
    for (size_t i = 0; i < sizeof malformed / sizeof *malformed; ++i)
        expect_message(fetch_body(malformed[i], 0), "response", "malformed JSON is reported");

    tl_str text = {0};
    for (int i = 0; i < 70; ++i) tl_str_push(&text, '[');
    tl_str_append_c(&text, "null");
    for (int i = 0; i < 70; ++i) tl_str_push(&text, ']');
    expect_message(fetch_body(tl_str_c(&text), 0), "complexity", "JSON depth bounded");
    tl_str_clear(&text);
    for (size_t i = 0; i <= TL_JSON_MAXIMUM_SIZE; ++i) tl_str_push(&text, ' ');
    expect_message(fetch_body(tl_str_c(&text), 0), "size limit", "JSON response size bounded");
    tl_str_free(&text);

    tl_json json;
    tl_str error = {0};
    CHECK(tl_json_parse(LIT("{\"b\":1,\"a\":\"x\\u0000y\",\"b\":-2.5e+3,\"c\":[true,false,null]}"), NULL, &json, &error), "valid document");
    CHECK(json.len == 3 && tl_sv_eq_c(tl_str_sv(&tl_json_get(&json, "b")->value), "-2.5e+3"), "last duplicate member wins");
    CHECK(tl_sv_eq(tl_json_string(&json, "a"), LIT("x\0y")) && !tl_json_string(&json, "b").len && !tl_json_get(&json, "d"), "member lookup");
    CHECK(tl_json_get(&json, "c")->len == 3, "array length");
    tl_json_free(&json);
    tl_str_free(&error);
}

static void test_errors_and_retries(void) {
    int calls;
    const answer recovers[] = {{503, NULL, NULL}, {200, EXACT, NULL}};
    expect_synced(fetch_track("Song", "Artist", "", 0, recovers, 2, &calls, NULL), 1, "First line", "temporary HTTP error retried");
    CHECK(calls == 2, "one retry is enough");
    expect_message(fetch_track("Song", "Artist", "", 0, &(answer){503, NULL, NULL}, 1, &calls, NULL), "503", "HTTP error is reported");
    CHECK(calls == 3, "retry attempts bounded");
    expect_message(fetch_track("Song", "Artist", "", 0, &(answer){429, NULL, NULL}, 1, &calls, NULL), "rate limiting", "rate limit is reported");
    CHECK(calls == 1, "rate limit does not retry");
    expect_message(fetch_track("Song", "Artist", "", 0, &(answer){404, NULL, NULL}, 1, NULL, NULL), "Lyrics were not found.", "404 is empty result");
    const answer fallback[] = {{200, "[{\"trackName\":\"Song\",\"artistName\":\"Other\",\"plainLyrics\":\"Readable fallback\"}]", NULL}, {503, NULL, NULL}};
    expect_plain(fetch_track("Song", "Artist", "", 0, fallback, 2, &calls, NULL), "Readable fallback", "optional failure preserves fallback");
    CHECK(calls == 2, "optional failure skips retry");
}

static void test_offline(void) {
    int calls;
    expect_message(fetch_track("Song", "Artist", "", 0, &(answer){0, NULL, "Network is unreachable"}, 1, &calls, NULL),
                   "Network is unreachable", "offline failures preserve the network error");
    CHECK(calls == 3, "offline failures are bounded");
}

static void *cancel_soon(void *cancel) {
    tl_sleep_seconds(0.05);
    tl_cancel_set(cancel, true);
    return NULL;
}

static void test_cancellation(void) {
    tl_track track = make_track("Song", "Artist", "", 0);
    tl_cancel *cancel = tl_cancel_new();
    server state = {.answers = &(answer){200, EXACT, NULL}, .count = 1};
    tl_cancel_set(cancel, true);
    tl_lyrics lyrics = tl_fetch_lyrics(&track, cancel, respond, &state);
    CHECK(state.calls == 0 && !tl_lyrics_available(&lyrics) && !lyrics.message.len, "pre-cancellation makes no request");
    tl_cancel_set(cancel, false);
    state.cancel = cancel;
    lyrics = tl_fetch_lyrics(&track, cancel, respond, &state);
    CHECK(state.calls == 1 && !tl_lyrics_available(&lyrics) && !lyrics.message.len, "cancellation during response discards result");
    tl_strs_free(&state.urls);

    tl_cancel_set(cancel, false);
    state = (server){.answers = &(answer){503, NULL, NULL}, .count = 1};
    pthread_t canceller;
    CHECK(pthread_create(&canceller, NULL, cancel_soon, cancel) == 0, "start cancelling thread");
    const double start = tl_monotonic_seconds();
    lyrics = tl_fetch_lyrics(&track, cancel, respond, &state);
    CHECK(tl_monotonic_seconds() - start < 0.3 && state.calls == 1 && !lyrics.message.len, "retry backoff responds promptly to cancellation");
    pthread_join(canceller, NULL);
    tl_strs_free(&state.urls);
    tl_cancel_unref(cancel);
    tl_track_free(&track);
}

/* With "slow", runs only the tests that wait for retries, so that the two
 * halves can run at the same time. Without arguments, runs everything. */
int main(int argc, char **argv) {
    setlocale(LC_CTYPE, "");
    const bool slow_only = argc > 1 && strcmp(argv[1], "slow") == 0;
    const bool fast_only = argc > 1 && strcmp(argv[1], "fast") == 0;
    if (!slow_only) {
        test_lrc();
        test_candidates();
        test_exact_and_query_encoding();
        test_cover_and_plain_fallbacks();
        test_ranking();
        test_json_and_unicode();
        test_cancellation();
    }
    if (!fast_only) {
        test_errors_and_retries();
        test_offline();
    }
    puts("Lyrics service tests passed.");
    return 0;
}
