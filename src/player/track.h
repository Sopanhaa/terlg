#ifndef TL_PLAYER_TRACK_H
#define TL_PLAYER_TRACK_H

#include "util/str.h"

/* A song reported by a player. A zeroed track is valid and empty. */
typedef struct {
    tl_str title;
    tl_str artist;
    tl_str album;
    tl_str player;
    double duration; /* seconds; 0 when unknown */
    tl_str track_id;
} tl_track;

void tl_track_free(tl_track *track);
tl_track tl_track_copy(const tl_track *track);
bool tl_track_equal(const tl_track *a, const tl_track *b);

/* Identifies a song regardless of player, timing and letter case. */
tl_str tl_track_key(const tl_track *track);
/* Like tl_track_key(), but separates recordings of different length. */
tl_str tl_track_lyrics_key(const tl_track *track);

#endif
