#ifndef TL_PLAYER_PLAYBACK_CLOCK_H
#define TL_PLAYER_PLAYBACK_CLOCK_H

#include "player/track.h"

#include <math.h>

/* An unknown playback position. Test positions with isfinite(). */
#define TL_UNKNOWN_POSITION ((double)NAN)

/* Estimates the playback position between player samples. A zeroed clock is
 * not usable: initialize it with TL_PLAYBACK_CLOCK_INIT. */
typedef struct {
    tl_str identity;
    double position;
    double sampled_at;
    double duration;
    bool playing;
} tl_playback_clock;

#define TL_PLAYBACK_CLOCK_INIT {.position = TL_UNKNOWN_POSITION}

/* Applies a sample taken at time now. An invalid or unknown position keeps the
 * previous estimate while the same track is playing. */
void tl_playback_clock_update(tl_playback_clock *clock, const tl_track *track, double position, tl_sv status,
                              double now);
double tl_playback_clock_position(const tl_playback_clock *clock, double now);
void tl_playback_clock_free(tl_playback_clock *clock);

#endif
