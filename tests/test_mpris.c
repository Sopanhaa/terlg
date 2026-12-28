#include "player/mpris.h"
#include "player/playback_clock.h"
#include "private_bus.h"
#include "util/monotonic.h"

static bool is(const tl_str *text, const char *expected) {
    const bool same = tl_sv_eq_c(tl_str_sv(text), expected);
    if (!same) fprintf(stderr, "got: \"%s\"\n", tl_str_c(text));
    return same;
}

static tl_player_sample read_player(const char *selection) {
    tl_mpris *mpris = tl_mpris_new(selection);
    tl_player_sample sample = {0};
    tl_str error = {0};
    CHECK(tl_mpris_read(mpris, &sample, &error), selection);
    tl_mpris_free(mpris);
    tl_str_free(&error);
    return sample;
}

/* Checks which title a selection finds. */
static void selects(const char *selection, const char *title) {
    tl_player_sample sample = read_player(selection);
    CHECK(is(&sample.track.title, title), selection);
    tl_player_sample_free(&sample);
}

static void read_fails(const char *selection, const char *message) {
    tl_mpris *mpris = tl_mpris_new(selection);
    tl_player_sample sample;
    tl_str error = {0};
    CHECK(!tl_mpris_read(mpris, &sample, &error) && is(&error, message), selection);
    tl_mpris_free(mpris);
    tl_str_free(&error);
}

static void read_log(const char *path, char *text, size_t size) {
    FILE *file = fopen(path, "r");
    text[file ? fread(text, 1, size - 1, file) : 0] = '\0';
    if (file) fclose(file);
}

static void test_no_players(void) {
    read_fails("", "No players found");
    read_fails("vlc", "No players found");
    tl_mpris *mpris = tl_mpris_new("");
    tl_strs names;
    tl_str error = {0};
    CHECK(tl_mpris_list(mpris, &names, &error) && !names.len, "an empty bus has no players");
    tl_mpris_free(mpris);
}

static void test_metadata(void) {
    const int vlc = bus_player("vlc.instance77", "title= Song \n Part ", "artist=First", "artist=Second", "album=Album",
                               "status=Playing", "position=12345678", "length=240000000", "trackid=/track/1", NULL);
    tl_player_sample sample = read_player("");
    CHECK(is(&sample.track.title, "Song \n Part") && is(&sample.track.artist, "First, Second") &&
              is(&sample.track.album, "Album") && is(&sample.track.track_id, "/track/1"), "track fields");
    CHECK(is(&sample.track.player, "vlc"), "the instance is not part of the player name");
    CHECK(is(&sample.status, "Playing") && sample.track.duration == 240 && fabs(sample.position - 12.345678) < 1e-8, "status and timing");
    tl_player_sample_free(&sample);
    bus_stop(vlc);

    const int sparse = bus_player("sparse", "title=Song", "status=Paused", "position=-5", "length_text=x", NULL);
    sample = read_player("sparse");
    CHECK(!sample.track.artist.len && !sample.track.album.len && !sample.track.track_id.len, "missing fields stay empty");
    CHECK(!isfinite(sample.position) && sample.track.duration == 0, "invalid timing is unknown");
    tl_player_sample_free(&sample);
    bus_stop(sparse);

    const int typed = bus_player("typed", "title=Song", "position=0", "length_text=2.5e6", NULL);
    sample = read_player("typed");
    CHECK(sample.position == 0 && sample.track.duration == 2.5, "zero is a known position; text lengths are read");
    tl_player_sample_free(&sample);
    bus_stop(typed);
}

static void test_selection(void) {
    const int vlc = bus_player("vlc.instance77", "title=Vlc", NULL);
    const int passive = bus_player("passive", "title=Passive", "control=0", NULL);
    const int empty = bus_player("empty", "metadata=0", NULL);
    selects("", "Vlc");
    selects("%any", "Vlc");
    selects("vlc", "Vlc");
    selects("vlc.instance77", "Vlc");
    selects("missing,passive,vlc", "Vlc");
    selects("passive,%any", "Vlc");
    read_fails("vl", "No players found");
    read_fails("VLC", "No players found");
    read_fails("passive", "No player could handle this command");
    read_fails("empty", "No player could handle this command");

    const int spotify = bus_player("spotify", "title=Spotify", NULL);
    selects("spotify,vlc", "Spotify");
    selects("vlc,spotify", "Vlc");
    selects(" vlc , spotify", "Vlc");
    selects(",vlc", "Vlc");
    selects("%any,vlc", "Spotify"); /* a named player keeps its own place */
    const int untitled = bus_player("untitled", "artist=Someone", NULL);
    read_fails("untitled", "No song is currently playing.");

    const int helper = bus_player("playerctld", "title=Helper", NULL);
    selects("playerctld", "Helper");
    tl_mpris *mpris = tl_mpris_new("");
    tl_strs names;
    tl_str error = {0};
    CHECK(tl_mpris_list(mpris, &names, &error) && names.len == 5, "every player except playerctld is listed");
    for (size_t i = 0; i < names.len; ++i) CHECK(!tl_sv_eq_c(tl_str_sv(&names.items[i]), "playerctld"), "playerctld is hidden");
    tl_strs_free(&names);
    tl_mpris_free(mpris);
    const int players[] = {vlc, passive, empty, spotify, untitled, helper};
    for (size_t i = 0; i < sizeof players / sizeof *players; ++i) bus_stop(players[i]);
}

static void test_commands(void) {
    char path[128], setting[160], text[256];
    bus_path(path, sizeof path, "commands");
    snprintf(setting, sizeof setting, "log=%s", path);
    const int passive = bus_player("passive", "control=0", setting, NULL);
    tl_mpris *mpris = tl_mpris_new("passive");
    tl_str error = {0};
    CHECK(!tl_mpris_command(mpris, TL_COMMAND_NEXT, &error) && is(&error, "No player could handle this command"), "refused command");
    tl_mpris_free(mpris);
    const int active = bus_player("active", "metadata=0", setting, NULL);
    mpris = tl_mpris_new("passive,active");
    CHECK(tl_mpris_command(mpris, TL_COMMAND_PLAY_PAUSE, &error) && tl_mpris_command(mpris, TL_COMMAND_NEXT, &error) &&
              tl_mpris_command(mpris, TL_COMMAND_PREVIOUS, &error), "send commands");
    read_log(path, text, sizeof text);
    CHECK(strcmp(text, "PlayPause\nNext\nPrevious\n") == 0, "commands reach the player that accepts them");
    tl_mpris_free(mpris);
    tl_str_free(&error);
    unlink(path);
    bus_stop(passive);
    bus_stop(active);
}

static void test_unresponsive_player(void) {
    const int hanging = bus_player("hanging", "hang=1", NULL);
    const double start = tl_monotonic_seconds();
    read_fails("hanging", "The music player did not respond within 2 seconds.");
    const double elapsed = tl_monotonic_seconds() - start;
    CHECK(elapsed > 1.8 && elapsed < 3, "waiting is bounded");
    bus_stop(hanging);
}

/* Players and the bus itself may come and go while the program runs. */
static void test_lost_connection(void) {
    const int player = bus_player("player", "title=Song", NULL);
    tl_mpris *mpris = tl_mpris_new("");
    tl_player_sample sample;
    tl_str error = {0};
    CHECK(tl_mpris_read(mpris, &sample, &error), "read player");
    tl_player_sample_free(&sample);
    bus_stop(player);
    CHECK(!tl_mpris_read(mpris, &sample, &error) && is(&error, "No players found"), "player closed");
    bus_stop(0);
    CHECK(!tl_mpris_read(mpris, &sample, &error), "bus closed");
    CHECK(!tl_mpris_read(mpris, &sample, &error) && contains(&error, "Could not connect to the D-Bus session bus"), "bus missing");
    tl_mpris_free(mpris);
    tl_str_free(&error);
}

int main(int argc, char **argv) {
    CHECK(argc == 2, "usage: test_mpris PATH_TO_MOCK_PLAYER");
    bus_start(argv[1]);
    test_no_players();
    test_metadata();
    test_selection();
    test_commands();
    test_unresponsive_player();
    test_lost_connection();
    puts("MPRIS tests passed.");
    return 0;
}
