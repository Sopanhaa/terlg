#include "player/playback_clock.h"
#include "player/player.h"
#include "test.h"

static tl_player_sample parse(const char *const fields[8], const char *player) {
    tl_str metadata = {0}, error = {0};
    for (int i = 0; i < 8; ++i) {
        if (i) tl_str_push(&metadata, '\x1f');
        tl_str_append_c(&metadata, fields[i]);
    }
    tl_player_sample sample;
    CHECK(tl_player_parse_metadata(tl_str_sv(&metadata), player, &sample, &error), "valid metadata");
    tl_str_free(&metadata);
    return sample;
}

static bool is(const tl_str *text, const char *expected) {
    return tl_sv_eq_c(tl_str_sv(text), expected);
}

static void rejects(tl_sv metadata, const char *message) {
    tl_player_sample sample;
    tl_str error = {0};
    CHECK(!tl_player_parse_metadata(metadata, "", &sample, &error) && contains(&error, message), message);
    tl_str_free(&error);
}

int main(void) {
    tl_player_sample sample = parse((const char *[]){"Song", "Artist", "Album", "brave", "Playing", "12345678", "240000000", "/track/1"}, "");
    CHECK(is(&sample.track.title, "Song") && is(&sample.track.artist, "Artist") && is(&sample.track.album, "Album") &&
              is(&sample.track.player, "brave") && is(&sample.track.track_id, "/track/1"), "Snapshot track fields");
    CHECK(sample.track.duration == 240 && is(&sample.status, "Playing"), "Snapshot duration/status");
    CHECK(fabs(sample.position - 12.345678) < 1e-8, "Positions use microseconds");
    tl_player_sample_free(&sample);

    sample = parse((const char *[]){"Song", "", "", "", "Paused", "", "", ""}, "vlc");
    CHECK(!sample.track.artist.len && !sample.track.album.len && !sample.track.track_id.len, "Empty metadata fields stay empty");
    CHECK(is(&sample.track.player, "vlc") && sample.track.duration == 0 && !isfinite(sample.position),
          "Explicit player fallback and unknown timing");
    tl_player_sample_free(&sample);

    sample = parse((const char *[]){"First\nSecond", "Artist", "", "", "Playing", "0", "2.5e6", ""}, "");
    CHECK(sample.position == 0 && sample.track.duration == 2.5 && is(&sample.track.title, "First\nSecond"),
          "Zero is a known position; multiline titles preserve fields");
    tl_player_sample_free(&sample);

    const char *const invalid[] = {"", "unknown", "nan", "inf", "-inf", "-1000000", "1oops", "0x10"};
    for (size_t i = 0; i < sizeof invalid / sizeof *invalid; ++i) {
        sample = parse((const char *[]){"Song", "Artist", "", "", "Playing", invalid[i], invalid[i], ""}, "");
        CHECK(!isfinite(sample.position) && sample.track.duration == 0, invalid[i]);
        tl_player_sample_free(&sample);
    }

    rejects(LIT("\x1f" "Artist\x1f\x1f\x1fPlaying\x1f" "0\x1f" "0\x1f"), "No song");
    rejects(LIT("Song\x1f" "Artist"), "metadata");
    rejects(LIT("a\x1f" "b\x1f" "c\x1f" "d\x1f" "e\x1f" "1\x1f" "2\x1f" "h\x1f" "extra"), "metadata");
    puts("Player metadata tests passed.");
    return 0;
}
