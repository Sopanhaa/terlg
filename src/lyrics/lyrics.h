#ifndef TL_LYRICS_LYRICS_H
#define TL_LYRICS_LYRICS_H

#include "lyrics/http.h"
#include "lyrics/lrc.h"
#include "player/track.h"

/* Lyrics for one track: synchronized, plain, or a message explaining why there
 * are none. A zeroed value is valid and empty. */
typedef struct {
    tl_timed_lines synced;
    tl_strs plain;
    tl_str message;
} tl_lyrics;

bool tl_lyrics_available(const tl_lyrics *lyrics);
tl_lyrics tl_lyrics_copy(const tl_lyrics *lyrics);
void tl_lyrics_free(tl_lyrics *lyrics);

/* Finds the best lyrics on LRCLIB. This blocks; cancelling gives an empty
 * result. get may be NULL to use curl. */
tl_lyrics tl_fetch_lyrics(const tl_track *track, const tl_cancel *cancel, tl_http_get_fn get, void *context);

#endif
