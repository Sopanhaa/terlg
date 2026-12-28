#ifndef TL_LYRICS_SEARCH_H
#define TL_LYRICS_SEARCH_H

#include "player/track.h"

typedef struct {
    tl_str title;
    tl_str artist; /* empty: search by title only */
} tl_query;

typedef struct {
    tl_query *items;
    size_t len;
    size_t cap;
} tl_queries;

/* Searches to try in order. Video titles such as "Artist - Song (Official
 * Video)" are taken apart into their likely song and artist. */
tl_queries tl_search_candidates(const tl_track *track);
void tl_queries_free(tl_queries *queries);

/* Folded names an artist may be listed under, without an "Owner's" prefix. */
tl_strs tl_artist_keys(tl_sv artist);

/* Whether a record's title, with or without its subtitle, is this title. */
bool tl_title_matches(tl_sv record, tl_sv title);

#endif
