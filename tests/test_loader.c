#include "lyrics/loader.h"
#include "test.h"
#include "util/monotonic.h"

#include <stdatomic.h>

/* What the fake lyrics service records and how it behaves. */
typedef struct {
    atomic_int calls;
    atomic_bool entered;
    atomic_bool released;
    atomic_bool cancelled;
} service;

static tl_track make_track(const char *title, double duration) {
    return (tl_track){.title = tl_str_copy(tl_sv_c(title)), .artist = tl_str_copy(LIT("Artist")),
                      .player = tl_str_copy(LIT("player")), .duration = duration};
}

static void request(tl_loader *loader, const char *title, double duration) {
    tl_track track = make_track(title, duration);
    tl_loader_request(loader, &track);
    tl_track_free(&track);
}

static bool poll_title(tl_loader *loader, const char *title, double duration, tl_lyrics *lyrics) {
    tl_track track = make_track(title, duration);
    const bool found = tl_loader_poll(loader, &track, lyrics);
    tl_track_free(&track);
    return found;
}

static tl_lyrics wait_result(tl_loader *loader, const char *title, double duration) {
    const double deadline = tl_monotonic_seconds() + 2;
    tl_lyrics lyrics = {0};
    while (!poll_title(loader, title, duration, &lyrics)) {
        CHECK(tl_monotonic_seconds() < deadline, "background result was not delivered");
        tl_sleep_seconds(0.002);
    }
    return lyrics;
}

static void wait_flag(atomic_bool *flag) {
    const double deadline = tl_monotonic_seconds() + 2;
    while (!atomic_load(flag)) {
        CHECK(tl_monotonic_seconds() < deadline, "worker did not start");
        tl_sleep_seconds(0.002);
    }
}

static void echo(void *context, const tl_track *track, const tl_cancel *cancel, tl_lyrics *lyrics) {
    (void)cancel;
    atomic_fetch_add(&((service *)context)->calls, 1);
    tl_strs_push(&lyrics->plain, tl_str_sv(&track->title));
}

static void fail_once(void *context, const tl_track *track, const tl_cancel *cancel, tl_lyrics *lyrics) {
    if (atomic_load(&((service *)context)->calls)) {
        echo(context, track, cancel, lyrics);
        return;
    }
    atomic_fetch_add(&((service *)context)->calls, 1);
    tl_str_append_c(&lyrics->message, "temporary failure");
}

static void block_first(void *context, const tl_track *track, const tl_cancel *cancel, tl_lyrics *lyrics) {
    service *state = context;
    if (tl_sv_eq_c(tl_str_sv(&track->title), "First")) {
        atomic_store(&state->entered, true);
        wait_flag(&state->released);
        atomic_store(&state->cancelled, tl_cancelled(cancel));
    }
    echo(context, track, cancel, lyrics);
}

static void until_cancelled(void *context, const tl_track *track, const tl_cancel *cancel, tl_lyrics *lyrics) {
    (void)track;
    (void)lyrics;
    service *state = context;
    atomic_store(&state->entered, true);
    while (!tl_cancelled(cancel)) tl_sleep_seconds(0.001);
    atomic_store(&state->cancelled, true);
}

static void expect_title(tl_loader *loader, const char *request_title, double duration, const char *expected) {
    tl_lyrics lyrics = wait_result(loader, request_title, duration);
    CHECK(lyrics.plain.len == 1 && tl_sv_eq_c(tl_str_sv(&lyrics.plain.items[0]), expected), "another song's result");
    tl_lyrics_free(&lyrics);
}

static void test_cache(void) {
    service state = {0};
    tl_loader *loader = tl_loader_new(2, echo, &state);
    CHECK(loader, "start loader");
    const char *const titles[] = {"First", "Second", "First", "Third", "Second"};
    for (size_t i = 0; i < 5; ++i) {
        request(loader, titles[i], 180);
        expect_title(loader, titles[i], 180, titles[i]);
    }
    CHECK(atomic_load(&state.calls) == 4, "least recently used cache eviction failed");
    request(loader, "SECOND", 180);
    expect_title(loader, "second", 180, "Second");
    CHECK(atomic_load(&state.calls) == 4, "same song should be reused across case changes");
    request(loader, "Second", 240);
    expect_title(loader, "Second", 240, "Second");
    CHECK(atomic_load(&state.calls) == 5, "recordings of different durations shared a cache entry");
    tl_loader_free(loader);
}

static void test_failures_are_not_cached(void) {
    service state = {0};
    tl_loader *loader = tl_loader_new(TL_LOADER_CACHE_SIZE, fail_once, &state);
    request(loader, "Song", 180);
    tl_lyrics lyrics = wait_result(loader, "Song", 180);
    CHECK(contains(&lyrics.message, "temporary failure"), "failure message was lost");
    tl_lyrics_free(&lyrics);
    request(loader, "Song", 180);
    expect_title(loader, "Song", 180, "Song");
    CHECK(atomic_load(&state.calls) == 2, "transient errors must not be cached");
    tl_loader_free(loader);
}

static void test_superseded_requests(void) {
    service state = {0};
    tl_loader *loader = tl_loader_new(0, block_first, &state);
    tl_lyrics lyrics = {0};
    request(loader, "First", 180);
    wait_flag(&state.entered);
    CHECK(!poll_title(loader, "First", 180, &lyrics), "poll blocked or fabricated a result");
    request(loader, "Skipped", 180);
    request(loader, "Latest", 180);
    atomic_store(&state.released, true);
    expect_title(loader, "Latest", 180, "Latest");
    CHECK(atomic_load(&state.cancelled) && atomic_load(&state.calls) == 2, "obsolete work was not cancelled/coalesced");
    CHECK(!poll_title(loader, "First", 180, &lyrics), "stale track result was published");
    /* Free with a delivered but unread result pending. */
    request(loader, "Unread", 180);
    tl_sleep_seconds(0.02);
    tl_loader_free(loader);
}

static void test_closing(void) {
    service state = {0};
    tl_loader *loader = tl_loader_new(0, until_cancelled, &state);
    request(loader, "Song", 180);
    wait_flag(&state.entered);
    request(loader, "Never started", 180);
    const double start = tl_monotonic_seconds();
    tl_loader_free(loader);
    CHECK(atomic_load(&state.cancelled) && tl_monotonic_seconds() - start < 0.25,
          "closing failed to cancel and reap the worker promptly");
}

int main(void) {
    test_cache();
    test_failures_are_not_cached();
    test_superseded_requests();
    test_closing();
    puts("Loader tests passed.");
    return 0;
}
