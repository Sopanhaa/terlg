#include "player/playback_clock.h"
#include "util/text.h"

void tl_playback_clock_update(tl_playback_clock *clock, const tl_track *track, double position, tl_sv status,
                              double now) {
    tl_str identity = {0};
    tl_str_append_field(&identity, tl_str_sv(&track->player));
    tl_str_append_field(&identity, tl_str_sv(&track->track_id));
    tl_str key = tl_track_key(track);
    tl_str_append(&identity, tl_str_sv(&key));
    tl_str_free(&key);

    if (!isfinite(position) || position < 0) {
        const bool same_track = tl_sv_eq(tl_str_sv(&identity), tl_str_sv(&clock->identity));
        position = same_track ? tl_playback_clock_position(clock, now) : TL_UNKNOWN_POSITION;
    }
    tl_str_free(&clock->identity);
    clock->identity = identity;
    clock->position = position;
    clock->sampled_at = now;
    clock->duration = isfinite(track->duration) && track->duration > 0 ? track->duration : 0;

    tl_str lower = tl_lowercase(status);
    clock->playing = tl_sv_eq_c(tl_str_sv(&lower), "playing");
    tl_str_free(&lower);
}

double tl_playback_clock_position(const tl_playback_clock *clock, double now) {
    if (!isfinite(clock->position)) return TL_UNKNOWN_POSITION;
    const double elapsed = clock->playing ? fmax(0, now - clock->sampled_at) : 0;
    const double position = clock->position + elapsed;
    return clock->duration > 0 ? fmin(position, clock->duration) : position;
}

void tl_playback_clock_free(tl_playback_clock *clock) {
    tl_str_free(&clock->identity);
}
