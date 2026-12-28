#include "player/track.h"
#include "util/text.h"

#include <math.h>

void tl_track_free(tl_track *track) {
    tl_str_free(&track->title);
    tl_str_free(&track->artist);
    tl_str_free(&track->album);
    tl_str_free(&track->player);
    tl_str_free(&track->track_id);
    track->duration = 0;
}

tl_track tl_track_copy(const tl_track *track) {
    return (tl_track){
        .title = tl_str_copy(tl_str_sv(&track->title)),
        .artist = tl_str_copy(tl_str_sv(&track->artist)),
        .album = tl_str_copy(tl_str_sv(&track->album)),
        .player = tl_str_copy(tl_str_sv(&track->player)),
        .duration = track->duration,
        .track_id = tl_str_copy(tl_str_sv(&track->track_id)),
    };
}

static bool same(const tl_str *a, const tl_str *b) {
    return tl_sv_eq(tl_str_sv(a), tl_str_sv(b));
}

bool tl_track_equal(const tl_track *a, const tl_track *b) {
    return same(&a->title, &b->title) && same(&a->artist, &b->artist) && same(&a->album, &b->album) &&
           same(&a->player, &b->player) && a->duration == b->duration && same(&a->track_id, &b->track_id);
}

static void append_lowercase_field(tl_str *key, const tl_str *value) {
    tl_str lower = tl_lowercase(tl_str_sv(value));
    tl_str_append_field(key, tl_str_sv(&lower));
    tl_str_free(&lower);
}

tl_str tl_track_key(const tl_track *track) {
    tl_str key = {0};
    append_lowercase_field(&key, &track->title);
    append_lowercase_field(&key, &track->artist);
    append_lowercase_field(&key, &track->album);
    return key;
}

tl_str tl_track_lyrics_key(const tl_track *track) {
    double rounded = 0;
    if (isfinite(track->duration) && track->duration > 0) {
        /* Round to nearest, ties to even. */
        rounded = floor(track->duration);
        const double fraction = track->duration - rounded;
        if (fraction > 0.5 || (fraction == 0.5 && fmod(rounded, 2.0) != 0)) ++rounded;
    }
    tl_str key = tl_track_key(track), seconds = {0};
    tl_str_appendf(&seconds, "%.0f", rounded);
    tl_str_append_field(&key, tl_str_sv(&seconds));
    tl_str_free(&seconds);
    return key;
}
