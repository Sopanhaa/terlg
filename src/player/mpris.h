#ifndef TL_PLAYER_MPRIS_H
#define TL_PLAYER_MPRIS_H

#include "player/track.h"

/*
 * Talks to music players over the D-Bus session bus using MPRIS:
 * https://specifications.freedesktop.org/mpris-spec/latest/
 *
 * Players are chosen the way playerctl chooses them. A selection is a
 * comma-separated list of names in order of preference. "vlc" also matches
 * instances such as "vlc.instance7", and "%any" or an empty selection matches
 * every player. Players that cannot handle a request are skipped.
 */
typedef struct tl_mpris tl_mpris;

typedef enum { TL_COMMAND_NONE, TL_COMMAND_PLAY_PAUSE, TL_COMMAND_NEXT, TL_COMMAND_PREVIOUS } tl_command;

/* What a player reported at one moment. */
typedef struct {
    tl_track track;
    double position; /* seconds, or TL_UNKNOWN_POSITION */
    tl_str status;
} tl_player_sample;

/* Connects when first used, and again after the connection is lost. */
tl_mpris *tl_mpris_new(const char *selection);
void tl_mpris_free(tl_mpris *mpris);

/* These block for at most about two seconds. They return false and set *error
 * on failure; otherwise the caller frees the result. */
bool tl_mpris_read(tl_mpris *mpris, tl_player_sample *sample, tl_str *error);
bool tl_mpris_command(tl_mpris *mpris, tl_command command, tl_str *error);
bool tl_mpris_list(tl_mpris *mpris, tl_strs *names, tl_str *error);

void tl_player_sample_free(tl_player_sample *sample);

#endif
