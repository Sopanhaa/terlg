#include "player/player.h"
#include "player/playback_clock.h"
#include "util/process.h"
#include "util/text.h"

#include <string.h>

/* Fields are separated by a control character that metadata does not contain. */
#define SEPARATOR "\x1f"

enum { TITLE, ARTIST, ALBUM, PLAYER, STATUS, POSITION, LENGTH, TRACK_ID, FIELD_COUNT };

static const char metadata_format[] =
    "{{title}}" SEPARATOR "{{artist}}" SEPARATOR "{{album}}" SEPARATOR "{{playerName}}" SEPARATOR
    "{{status}}" SEPARATOR "{{position}}" SEPARATOR "{{mpris:length}}" SEPARATOR "{{mpris:trackid}}";

void tl_player_sample_free(tl_player_sample *sample) {
    tl_track_free(&sample->track);
    tl_str_free(&sample->status);
}

/* Converts decimal microseconds; negative or malformed values are unknown. */
static double seconds(tl_sv text) {
    double value;
    for (size_t i = 0; i < text.len; ++i) {
        if (!text.data[i] || !strchr("0123456789+-.eE", text.data[i])) return TL_UNKNOWN_POSITION;
    }
    if (!tl_parse_double(text, &value) || value < 0) return TL_UNKNOWN_POSITION;
    return value / 1000000.0;
}

static bool run_playerctl(const char *player, const char *command, const char *format, tl_str *output,
                          tl_str *error) {
    tl_sv args[6];
    size_t count = 0;
    args[count++] = tl_sv_c("playerctl");
    if (*player) {
        args[count++] = tl_sv_c("--player");
        args[count++] = tl_sv_c(player);
    }
    args[count++] = tl_sv_c(command);
    if (format) {
        args[count++] = tl_sv_c("--format");
        args[count++] = tl_sv_c(format);
    }
    tl_process_result result = tl_run_process(args, count, 2.0, NULL);
    const bool success = !result.timed_out && result.exit_code == 0;
    if (success && output) {
        size_t len = result.output.len;
        while (len && strchr("\r\n", result.output.data[len - 1]) && result.output.data[len - 1]) --len;
        tl_str_set(output, tl_sv_sub(tl_str_sv(&result.output), 0, len));
    } else if (!success) {
        const tl_sv message = tl_trim(tl_str_sv(&result.error));
        tl_str_set(error, result.timed_out ? tl_sv_c("The music player did not respond within 2 seconds.")
                          : message.len    ? message
                                           : tl_sv_c("No active music player found."));
    }
    tl_process_result_free(&result);
    return success;
}

bool tl_player_command(const char *player, const char *command, tl_str *error) {
    return run_playerctl(player, command, NULL, NULL, error);
}

bool tl_player_parse_metadata(tl_sv metadata, const char *player, tl_player_sample *sample, tl_str *error) {
    tl_sv fields[FIELD_COUNT] = {{0}};
    size_t count = 0;
    for (size_t begin = 0;; ++count) {
        const size_t end = tl_sv_find(metadata, SEPARATOR, begin);
        if (count < FIELD_COUNT)
            fields[count] = tl_trim(tl_sv_sub(metadata, begin, end == TL_NPOS ? end : end - begin));
        if (end == TL_NPOS) break;
        begin = end + 1;
    }
    ++count;
    if (!fields[TITLE].len) {
        tl_str_set(error, tl_sv_c("No song is currently playing."));
        return false;
    }
    if (count != FIELD_COUNT) {
        tl_str_set(error, tl_sv_c("Could not read the player's song metadata."));
        return false;
    }
    const double duration = seconds(fields[LENGTH]);
    *sample = (tl_player_sample){
        .track = {
            .title = tl_str_copy(fields[TITLE]),
            .artist = tl_str_copy(fields[ARTIST]),
            .album = tl_str_copy(fields[ALBUM]),
            .player = tl_str_copy(fields[PLAYER].len ? fields[PLAYER] : tl_sv_c(player)),
            .duration = isfinite(duration) ? duration : 0,
            .track_id = tl_str_copy(fields[TRACK_ID]),
        },
        .position = seconds(fields[POSITION]),
        .status = tl_str_copy(fields[STATUS]),
    };
    return true;
}

bool tl_player_read(const char *player, tl_player_sample *sample, tl_str *error) {
    tl_str metadata = {0};
    const bool success = run_playerctl(player, "metadata", metadata_format, &metadata, error) &&
                         tl_player_parse_metadata(tl_str_sv(&metadata), player, sample, error);
    tl_str_free(&metadata);
    return success;
}
