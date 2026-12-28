#ifndef TL_LYRICS_LOADER_H
#define TL_LYRICS_LOADER_H

#include "lyrics/lyrics.h"

#define TL_LOADER_CACHE_SIZE 64

/* Loads lyrics on a background thread and caches the most recent ones. */
typedef struct tl_loader tl_loader;

/* Fills *lyrics, which starts empty. Runs on the background thread. */
typedef void (*tl_loader_fetch_fn)(void *context, const tl_track *track, const tl_cancel *cancel, tl_lyrics *lyrics);

/* fetch may be NULL to search LRCLIB. Returns NULL if no thread can start. */
tl_loader *tl_loader_new(size_t cache_size, tl_loader_fetch_fn fetch, void *context);

/* Starts loading a track and cancels whatever was loading before. */
void tl_loader_request(tl_loader *loader, const tl_track *track);

/* Moves the finished result for this track to *lyrics, once. Never blocks. */
bool tl_loader_poll(tl_loader *loader, const tl_track *track, tl_lyrics *lyrics);

/* Cancels loading, waits for the thread, and frees everything. */
void tl_loader_free(tl_loader *loader);

#endif
