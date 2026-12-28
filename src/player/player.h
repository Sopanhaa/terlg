#ifndef TL_PLAYER_PLAYER_H
#define TL_PLAYER_PLAYER_H

#include "player/track.h"

/* What a player reported at one moment. */
typedef struct {
    tl_track track;
    double position; /* seconds, or TL_UNKNOWN_POSITION */
    tl_str status;
} tl_player_sample;

void tl_player_sample_free(tl_player_sample *sample);

/* These return false and set *error on failure. An empty player name selects
 * any player. On success the caller frees *sample. */
bool tl_player_command(const char *player, const char *command, tl_str *error);
bool tl_player_read(const char *player, tl_player_sample *sample, tl_str *error);
bool tl_player_parse_metadata(tl_sv metadata, const char *player, tl_player_sample *sample, tl_str *error);

#endif
