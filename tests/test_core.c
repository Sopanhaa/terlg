#include "config/config.h"
#include "player/playback_clock.h"
#include "test.h"
#include "util/monotonic.h"
#include "util/text.h"

#include <locale.h>

static tl_track make_track(const char *title, const char *artist, const char *album, const char *player,
                           double duration, const char *id) {
    return (tl_track){.title = tl_str_copy(tl_sv_c(title)), .artist = tl_str_copy(tl_sv_c(artist)),
                      .album = tl_str_copy(tl_sv_c(album)), .player = tl_str_copy(tl_sv_c(player)),
                      .duration = duration, .track_id = tl_str_copy(tl_sv_c(id))};
}

static bool near(double value, double expected) {
    return isfinite(value) && fabs(value - expected) < 1e-8;
}

static bool same_key(tl_str (*key)(const tl_track *), const tl_track *a, const tl_track *b) {
    tl_str right = key(b);
    const bool same = take_equals(key(a), tl_str_sv(&right));
    tl_str_free(&right);
    return same;
}

static void test_strings(void) {
    tl_str text = {0};
    CHECK(!*tl_str_c(&text) && tl_str_sv(&text).len == 0, "zeroed string is empty");
    tl_str_append(&text, LIT("a\0b"));
    tl_str_appendf(&text, "%d", 42);
    CHECK(tl_sv_eq(tl_str_sv(&text), LIT("a\0b42")), "embedded NUL bytes are kept");
    tl_str_set(&text, tl_sv_sub(tl_str_sv(&text), 2, 2));
    CHECK(tl_sv_eq_c(tl_str_sv(&text), "b4"), "a string can be set from its own contents");
    tl_str_free(&text);
    CHECK(tl_sv_sub(LIT("abc"), 9, 1).len == 0 && tl_sv_eq_c(tl_sv_sub(LIT("abc"), 1, TL_NPOS), "bc"), "sub-views are bounded");
    CHECK(tl_sv_compare(LIT("ab"), LIT("abc")) < 0 && tl_sv_compare(LIT("\xff"), LIT("a")) > 0, "byte ordering");
    CHECK(!tl_sv_at(LIT("ab"), 1, "bc") && tl_sv_at(LIT("abc"), 1, "bc"), "prefix comparison is bounded");

    tl_strs lines = tl_split_lines(LIT("a\r\nb\r\rc\n"));
    CHECK(lines.len == 4 && tl_sv_eq_c(tl_str_sv(&lines.items[1]), "b") && lines.items[2].len == 0 &&
              tl_sv_eq_c(tl_str_sv(&lines.items[3]), "c"), "mixed line endings");
    tl_strs_free(&lines);

    double value = 0;
    CHECK(tl_parse_double(LIT("-1.5e1"), &value) && value == -15, "number parsing");
    const char *const invalid[] = {"", "x", "1x", "1 ", "nan", "inf", "1e999"};
    for (size_t i = 0; i < sizeof invalid / sizeof *invalid; ++i)
        CHECK(!tl_parse_double(tl_sv_c(invalid[i]), &value), invalid[i]);
    CHECK(!tl_parse_double(LIT("1\0"), &value), "number followed by NUL");
}

static void test_text(void) {
    CHECK(tl_sv_eq_c(tl_trim(LIT(" \t First\nSecond \r\n")), "First\nSecond"), "Trim preserves internal newlines");
    CHECK(tl_trim(LIT(" \n ")).len == 0, "Trim of blank text");
    CHECK(take_equals(tl_fold(LIT("Stra\u00dfe, \u0130 \u03c2\xff!"), true), LIT("strassei\u03c3")), "folding for comparison");
    if (MB_CUR_MAX > 1) {
        CHECK(take_equals(tl_lowercase(LIT("CAF\u00c9 Stra\u00dfe")), LIT("caf\u00e9 strasse")), "UTF-8 artist case folding");
        CHECK(tl_sv_eq_c(tl_trim(LIT("\u3000Song\u00a0")), "Song"), "Unicode whitespace trimming");
    }
}

static void test_track_keys(void) {
    tl_track first = make_track("Song", "Artist", "Album", "brave", 200, "/track/1");
    tl_track second = make_track("SONG", "ARTIST", "ALBUM", "vlc", 200.49, "/track/2");
    CHECK(same_key(tl_track_key, &first, &second), "Track identity ignores case, player and timing");
    CHECK(same_key(tl_track_lyrics_key, &first, &second), "Cache rounds durations");
    second.duration = 200.5;
    CHECK(same_key(tl_track_lyrics_key, &first, &second), "Duration ties round to even");
    first.duration = 202;
    second.duration = 201.5;
    CHECK(same_key(tl_track_lyrics_key, &first, &second), "Odd duration ties round up");
    CHECK(take_equals(tl_track_lyrics_key(&first), LIT("4:song6:artist5:album3:202")), "Cache separates recording duration");
    first.duration = 0;
    const double invalid[] = {-1, INFINITY, NAN};
    for (size_t i = 0; i < 3; ++i) {
        second.duration = invalid[i];
        CHECK(same_key(tl_track_lyrics_key, &first, &second), "Invalid durations use zero cache key");
    }
    tl_track copy = tl_track_copy(&first);
    CHECK(tl_track_equal(&first, &copy) && !tl_track_equal(&first, &second), "Track copy and comparison");
    tl_track_free(&copy);
    tl_track_free(&first);
    tl_track_free(&second);

    first = make_track("a:b", "c", "", "", 0, "");
    second = make_track("a", "b:c", "", "", 0, "");
    tl_str key = tl_track_key(&second);
    tl_str other = tl_track_key(&first);
    CHECK(!tl_sv_eq(tl_str_sv(&key), tl_str_sv(&other)), "Track key avoids field collisions");
    tl_str_free(&key);
    tl_str_free(&other);
    tl_track_free(&first);
    tl_track_free(&second);
}

static void test_clock(void) {
    const tl_sv playing = LIT("Playing");
    tl_track track = make_track("Song", "Artist", "", "brave", 0, "/track/1");
    tl_playback_clock clock = TL_PLAYBACK_CLOCK_INIT;
#define UPDATE(position, status, now) tl_playback_clock_update(&clock, &track, position, status, now)
#define AT(now) tl_playback_clock_position(&clock, now)
    CHECK(!isfinite(AT(1)), "New clock has no position");
    UPDATE(10, playing, 100);
    CHECK(near(AT(102.75), 12.75), "Playing clock interpolation");
    CHECK(near(AT(99), 10), "Clock does not run backwards before anchor");
    UPDATE(TL_UNKNOWN_POSITION, playing, 105);
    CHECK(near(AT(107), 17), "Missing samples preserve timeline");
    UPDATE(TL_UNKNOWN_POSITION, LIT("Paused"), 107);
    CHECK(near(AT(110), 17), "Pause preserves interpolation and freezes clock");
    UPDATE(TL_UNKNOWN_POSITION, playing, 110);
    CHECK(near(AT(112), 19), "Resume preserves missing position");
    UPDATE(15, LIT("Paused"), 100);
    CHECK(near(AT(120), 15), "Paused playback freezes clock");
    UPDATE(15, LIT("Stopped"), 100);
    CHECK(near(AT(120), 15), "Stopped playback freezes clock");
    UPDATE(30, playing, 100);
    UPDATE(2, playing, 105);
    CHECK(near(AT(106), 3), "Backward seek is authoritative");
    UPDATE(60, playing, 107);
    CHECK(near(AT(108), 61), "Forward seek is authoritative");
    UPDATE(10, playing, 110);
    UPDATE(10, playing, 111);
    CHECK(near(AT(112), 11), "Repeated valid sample is authoritative");

    const char *const changes[][3] = {{"Other", "brave", "/track/1"}, {"Song", "vlc", "/track/1"}, {"Song", "brave", "/track/2"}};
    for (size_t i = 0; i < 3; ++i) {
        UPDATE(10, playing, 100);
        tl_track changed = make_track(changes[i][0], "Artist", "", changes[i][1], 0, changes[i][2]);
        tl_playback_clock_update(&clock, &changed, TL_UNKNOWN_POSITION, playing, 105);
        CHECK(!isfinite(AT(110)), "New song/player/track clears unavailable timing");
        tl_track_free(&changed);
    }
    track.duration = 12;
    UPDATE(10, playing, 100);
    CHECK(near(AT(110), 12), "Clock clamps to known track duration");
    UPDATE(-1, LIT("Paused"), 111);
    CHECK(near(AT(115), 12), "Invalid sample preserves known timeline");
#undef UPDATE
#undef AT
    tl_playback_clock_free(&clock);
    tl_track_free(&track);
    CHECK(tl_monotonic_seconds() > 0, "Monotonic clock available");
}

static tl_action parse(tl_config *config, tl_str *error, char *a, char *b, char *c) {
    char *argv[] = {"terlg", a, b, c, NULL};
    int argc = 1;
    while (argv[argc]) ++argc;
    tl_str_clear(error);
    return tl_config_parse(argc, argv, config, error);
}

static void test_config(void) {
    tl_config config;
    tl_str error = {0};
    CHECK(parse(&config, &error, NULL, NULL, NULL) == TL_ACTION_RUN && config.refresh == 0.5 && config.offset == 0 &&
              !*config.player, "default settings");
    CHECK(parse(&config, &error, "--player=a=b", "--offset", "-1.5") == TL_ACTION_RUN && config.offset == -1.5 &&
              tl_sv_eq_c(tl_sv_c(config.player), "a=b"), "both option forms");
    CHECK(parse(&config, &error, "--refresh", "0.1", "-V") == TL_ACTION_VERSION, "version after other options");
    CHECK(parse(&config, &error, "-h", "--bad", NULL) == TL_ACTION_HELP, "first action wins");
    CHECK(parse(&config, &error, "--bad", "-h", NULL) == TL_ACTION_ERROR && contains(&error, "Unknown option: --bad."), "unknown option");
    CHECK(parse(&config, &error, "--offset", NULL, NULL) == TL_ACTION_ERROR && contains(&error, "--offset requires a value"), "missing value");
    CHECK(parse(&config, &error, "--refresh=nan", NULL, NULL) == TL_ACTION_ERROR && contains(&error, "finite number"), "invalid number");
    CHECK(parse(&config, &error, "--refresh=0", NULL, NULL) == TL_ACTION_ERROR && contains(&error, "at least 0.1"), "minimum refresh");
    CHECK(parse(&config, &error, "--player", "", NULL) == TL_ACTION_ERROR && contains(&error, "nonempty player"), "empty player");
    tl_str_free(&error);
}

int main(void) {
    setlocale(LC_ALL, "");
    test_strings();
    test_text();
    test_track_keys();
    test_clock();
    test_config();
    puts("Core text, track, playback clock and configuration tests passed.");
    return 0;
}
