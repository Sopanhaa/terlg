#include "lyrics/loader.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    tl_str key;
    tl_lyrics lyrics;
} entry;

struct tl_loader {
    /* These never change while the thread runs. */
    pthread_t thread;
    size_t cache_size;
    tl_loader_fetch_fn fetch;
    void *context;

    pthread_mutex_t mutex; /* protects everything below */
    pthread_cond_t changed;
    bool closed;
    bool has_pending;
    tl_track pending;
    tl_cancel *active; /* cancels the latest request */
    bool has_result;
    entry result;
    entry *cache; /* least recently used first */
    size_t cached;
};

static void entry_free(entry *item) {
    tl_str_free(&item->key);
    tl_lyrics_free(&item->lyrics);
}

static void fetch_from_service(void *context, const tl_track *track, const tl_cancel *cancel, tl_lyrics *lyrics) {
    (void)context;
    *lyrics = tl_fetch_lyrics(track, cancel, NULL, NULL);
}

static void clear_pending(tl_loader *loader) {
    if (loader->has_pending) tl_track_free(&loader->pending);
    loader->has_pending = false;
}

static void clear_result(tl_loader *loader) {
    if (loader->has_result) entry_free(&loader->result);
    loader->has_result = false;
}

/* Finds a cached entry and makes it the most recently used. */
static entry *find_cached(tl_loader *loader, tl_sv key) {
    for (size_t i = 0; i < loader->cached; ++i) {
        if (!tl_sv_eq(tl_str_sv(&loader->cache[i].key), key)) continue;
        const entry found = loader->cache[i];
        memmove(&loader->cache[i], &loader->cache[i + 1], (loader->cached - i - 1) * sizeof found);
        loader->cache[loader->cached - 1] = found;
        return &loader->cache[loader->cached - 1];
    }
    return NULL;
}

static void add_to_cache(tl_loader *loader, tl_sv key, const tl_lyrics *lyrics) {
    if (!loader->cache_size) return;
    entry *existing = find_cached(loader, key);
    if (existing) {
        tl_lyrics_free(&existing->lyrics);
        existing->lyrics = tl_lyrics_copy(lyrics);
        return;
    }
    if (loader->cached == loader->cache_size) {
        entry_free(&loader->cache[0]);
        memmove(&loader->cache[0], &loader->cache[1], --loader->cached * sizeof *loader->cache);
    }
    loader->cache[loader->cached++] = (entry){tl_str_copy(key), tl_lyrics_copy(lyrics)};
}

static void *run(void *argument) {
    tl_loader *loader = argument;
    pthread_mutex_lock(&loader->mutex);
    for (;;) {
        while (!loader->closed && !loader->has_pending) pthread_cond_wait(&loader->changed, &loader->mutex);
        if (loader->closed) break;
        tl_track track = loader->pending;
        loader->has_pending = false;
        tl_cancel *cancel = tl_cancel_ref(loader->active);
        pthread_mutex_unlock(&loader->mutex);

        entry loaded = {.key = tl_track_lyrics_key(&track)};
        loader->fetch(loader->context, &track, cancel, &loaded.lyrics);
        tl_track_free(&track);

        pthread_mutex_lock(&loader->mutex);
        if (loader->closed || tl_cancelled(cancel)) {
            entry_free(&loaded);
        } else {
            if (tl_lyrics_available(&loaded.lyrics)) add_to_cache(loader, tl_str_sv(&loaded.key), &loaded.lyrics);
            clear_result(loader);
            loader->result = loaded;
            loader->has_result = true;
        }
        tl_cancel_unref(cancel);
    }
    pthread_mutex_unlock(&loader->mutex);
    return NULL;
}

tl_loader *tl_loader_new(size_t cache_size, tl_loader_fetch_fn fetch, void *context) {
    tl_loader *loader = tl_alloc_zeroed(1, sizeof *loader);
    loader->cache_size = cache_size;
    loader->cache = tl_alloc_zeroed(cache_size, sizeof *loader->cache);
    loader->fetch = fetch ? fetch : fetch_from_service;
    loader->context = context;
    pthread_mutex_init(&loader->mutex, NULL);
    pthread_cond_init(&loader->changed, NULL);
    if (pthread_create(&loader->thread, NULL, run, loader) != 0) {
        pthread_cond_destroy(&loader->changed);
        pthread_mutex_destroy(&loader->mutex);
        free(loader->cache);
        free(loader);
        return NULL;
    }
    return loader;
}

void tl_loader_request(tl_loader *loader, const tl_track *track) {
    tl_str key = tl_track_lyrics_key(track);
    pthread_mutex_lock(&loader->mutex);
    tl_cancel_set(loader->active, true);
    clear_pending(loader);
    clear_result(loader);
    const entry *cached = find_cached(loader, tl_str_sv(&key));
    if (cached) {
        loader->result = (entry){tl_str_copy(tl_str_sv(&key)), tl_lyrics_copy(&cached->lyrics)};
        loader->has_result = true;
    } else {
        tl_cancel_unref(loader->active);
        loader->active = tl_cancel_new();
        loader->pending = tl_track_copy(track);
        loader->has_pending = true;
        pthread_cond_signal(&loader->changed);
    }
    pthread_mutex_unlock(&loader->mutex);
    tl_str_free(&key);
}

bool tl_loader_poll(tl_loader *loader, const tl_track *track, tl_lyrics *lyrics) {
    pthread_mutex_lock(&loader->mutex);
    bool found = false;
    if (loader->has_result) {
        tl_str key = tl_track_lyrics_key(track);
        found = tl_sv_eq(tl_str_sv(&loader->result.key), tl_str_sv(&key));
        tl_str_free(&key);
    }
    if (found) {
        *lyrics = loader->result.lyrics;
        loader->result.lyrics = (tl_lyrics){0};
        clear_result(loader);
    }
    pthread_mutex_unlock(&loader->mutex);
    return found;
}

void tl_loader_free(tl_loader *loader) {
    if (!loader) return;
    pthread_mutex_lock(&loader->mutex);
    loader->closed = true;
    tl_cancel_set(loader->active, true);
    pthread_cond_signal(&loader->changed);
    pthread_mutex_unlock(&loader->mutex);
    /* Requests and retry waits observe cancellation, so this is prompt. */
    pthread_join(loader->thread, NULL);

    clear_pending(loader);
    clear_result(loader);
    tl_cancel_unref(loader->active);
    for (size_t i = 0; i < loader->cached; ++i) entry_free(&loader->cache[i]);
    free(loader->cache);
    pthread_cond_destroy(&loader->changed);
    pthread_mutex_destroy(&loader->mutex);
    free(loader);
}
