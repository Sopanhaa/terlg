#include "app.h"
#include "lyrics/loader.h"
#include "player/playback_clock.h"
#include "player/mpris.h"
#include "ui/terminal.h"
#include "ui/view.h"
#include "util/monotonic.h"

#include <math.h>

#define FOLLOW (-1) /* scroll with the current lyric */
#define OFFSET_STEP 0.25
#define NOTICE_SECONDS 4.0
#define UNKNOWN_SECOND (-1.0)

typedef struct {
    const tl_config *config;
    tl_mpris *mpris;
    tl_loader *loader;
    tl_playback_clock clock;

    tl_track track;
    tl_str lyrics_key; /* the song whose lyrics were requested */
    tl_lyrics lyrics;
    tl_str status;
    tl_str message;        /* shown instead of lyrics */
    tl_str playback_error; /* shown instead of message */
    tl_str notice;
    double notice_until;
    double next_poll;

    bool overview;
    int scroll;
    tl_viewport viewport;
    double offset;

    bool redraw;
    double shown_second;
    int shown_line;
} app;

static void set_text(tl_str *text, const char *value) {
    tl_str_set(text, tl_sv_c(value));
}

tl_command tl_playback_command(int key) {
    switch (key) {
    case ' ': return TL_COMMAND_PLAY_PAUSE;
    case 'n':
    case 'N': return TL_COMMAND_NEXT;
    case 'b':
    case 'B': return TL_COMMAND_PREVIOUS;
    default: return TL_COMMAND_NONE;
    }
}

static void change_offset(app *state, double change) {
    state->offset += change;
    /* Very large offsets would lose precision by rounding. */
    if (fabs(state->offset) < 1e12) state->offset = round(state->offset * 100) / 100;
}

static void scroll_by(app *state, int rows) {
    const int target = state->viewport.start + rows;
    state->scroll = target < 0 ? 0 : target > state->viewport.maximum ? state->viewport.maximum : target;
}

/* Handles keys that only change the display. */
static void handle_key(app *state, int key) {
    switch (key) {
    case '\t':
    case TL_KEY_BACK_TAB:
    case TL_KEY_LEFT:
    case TL_KEY_RIGHT:
        state->overview = !state->overview;
        state->scroll = FOLLOW;
        break;
    case '1':
    case '2':
        state->overview = key == '1';
        state->scroll = FOLLOW;
        break;
    case TL_KEY_UP: scroll_by(state, -1); break;
    case TL_KEY_DOWN: scroll_by(state, 1); break;
    case TL_KEY_PAGE_UP: scroll_by(state, -5); break;
    case TL_KEY_PAGE_DOWN: scroll_by(state, 5); break;
    case TL_KEY_HOME: state->scroll = 0; break;
    case TL_KEY_END: state->scroll = state->viewport.maximum; break;
    case 'f':
    case 'F': state->scroll = FOLLOW; break;
    case ']':
    case '+':
    case '=': change_offset(state, OFFSET_STEP); break;
    case '[':
    case '-':
    case '_': change_offset(state, -OFFSET_STEP); break;
    case '0': state->offset = 0; break;
    default: break;
    }
}

static void send_command(app *state, tl_command command) {
    tl_str error = {0};
    if (tl_mpris_command(state->mpris, command, &error)) {
        tl_str_clear(&state->notice);
    } else {
        set_text(&state->notice, "Playback control failed: ");
        tl_str_append(&state->notice, tl_str_sv(&error));
        state->notice_until = tl_monotonic_seconds() + NOTICE_SECONDS;
    }
    tl_str_free(&error);
}

/* Takes the contents of sample. */
static void apply_sample(app *state, tl_player_sample *sample, double sampled_at) {
    if (!tl_track_equal(&sample->track, &state->track) || state->playback_error.len ||
        !tl_sv_eq(tl_str_sv(&sample->status), tl_str_sv(&state->status))) state->redraw = true;
    if (!tl_sv_eq(tl_str_sv(&sample->track.player), tl_str_sv(&state->track.player)) ||
        !tl_sv_eq(tl_str_sv(&sample->track.track_id), tl_str_sv(&state->track.track_id))) state->scroll = FOLLOW;
    tl_playback_clock_update(&state->clock, &sample->track, sample->position, tl_str_sv(&sample->status), sampled_at);
    tl_str_clear(&state->playback_error);
    tl_str_free(&state->status);
    tl_track_free(&state->track);
    state->status = sample->status;
    state->track = sample->track;

    tl_str key = tl_track_lyrics_key(&state->track);
    if (tl_sv_eq(tl_str_sv(&key), tl_str_sv(&state->lyrics_key))) {
        tl_str_free(&key);
        return;
    }
    tl_str_free(&state->lyrics_key);
    state->lyrics_key = key;
    tl_lyrics_free(&state->lyrics);
    set_text(&state->message, "Loading lyrics...");
    state->scroll = FOLLOW;
    tl_loader_request(state->loader, &state->track);
}

static void poll_player(app *state) {
    tl_player_sample sample;
    tl_str error = {0};
    const double started = tl_monotonic_seconds();
    if (tl_mpris_read(state->mpris, &sample, &error)) {
        /* The position was measured somewhere between asking and hearing back. */
        apply_sample(state, &sample, (started + tl_monotonic_seconds()) / 2);
    } else if (!tl_sv_eq(tl_str_sv(&error), tl_str_sv(&state->playback_error))) {
        tl_str_set(&state->playback_error, tl_str_sv(&error));
        state->redraw = true;
    }
    tl_str_free(&error);
    state->next_poll = tl_monotonic_seconds() + state->config->refresh;
}

static void poll_lyrics(app *state) {
    tl_lyrics loaded;
    if (!tl_loader_poll(state->loader, &state->track, &loaded)) return;
    tl_lyrics_free(&state->lyrics);
    state->lyrics = loaded;
    tl_str_set(&state->message, tl_str_sv(&loaded.message));
    state->redraw = true;
}

/* Draws when something visible changed. Returns false if drawing fails. */
static bool update_screen(app *state, const tl_terminal *terminal) {
    const tl_str *message = state->playback_error.len ? &state->playback_error : &state->message;
    tl_view view = {
        .track = &state->track, .lyrics = &state->lyrics, .offset = state->offset,
        .position = tl_playback_clock_position(&state->clock, tl_monotonic_seconds()),
        .status = tl_str_sv(&state->status), .message = tl_str_sv(message),
        .overview = state->overview, .scroll = state->scroll,
    };
    const double second = isfinite(view.position) ? floor(view.position) : UNKNOWN_SECOND;
    const int line = tl_view_active_line(&view);
    if (second != state->shown_second || line != state->shown_line) state->redraw = true;
    state->shown_second = second;
    state->shown_line = line;
    if (state->notice.len && tl_monotonic_seconds() >= state->notice_until) {
        tl_str_clear(&state->notice);
        state->redraw = true;
    }
    if (!state->redraw) return true;
    state->redraw = false;
    view.notice = tl_str_sv(&state->notice);
    return tl_view_draw(&view, terminal, &state->viewport);
}

/* Runs until the user quits, or until something fails and sets *error. */
static void run_loop(app *state, const tl_terminal *terminal, const char **error) {
    tl_keyboard keyboard = {0};
    bool first = true;
    while (!tl_stop_signal()) {
        const double wait_ms = (state->next_poll - tl_monotonic_seconds()) * 1000;
        const int timeout = first ? 0 : (int)fmax(0, fmin(wait_ms, 50));
        int key;
        if (!tl_keyboard_next(&keyboard, timeout, &key, error)) return;
        if (tl_stop_signal() || key == 'q' || key == 'Q' || key == TL_KEY_INTERRUPT) break;
        if (tl_take_resize() || key != TL_KEY_NONE || first) state->redraw = true;
        first = false;
        handle_key(state, key);
        const tl_command command = tl_playback_command(key);
        if (command != TL_COMMAND_NONE) send_command(state, command);
        if (command != TL_COMMAND_NONE || tl_monotonic_seconds() >= state->next_poll) poll_player(state);
        poll_lyrics(state);
        if (!update_screen(state, terminal)) {
            *error = "Cannot write to the terminal.";
            return;
        }
    }
}

int tl_app_run(const tl_config *config, tl_str *error) {
    app state = {
        .config = config, .clock = TL_PLAYBACK_CLOCK_INIT, .scroll = FOLLOW, .offset = config->offset,
        .shown_second = UNKNOWN_SECOND, .shown_line = -1,
    };
    const char *problem = NULL;
    tl_signals signals;
    tl_terminal terminal = {0};
    if (!tl_signals_install(&signals)) {
        problem = "Cannot install terminal signal handlers.";
    } else if (tl_terminal_open(&terminal, &problem)) {
        state.loader = tl_loader_new(TL_LOADER_CACHE_SIZE, NULL, NULL);
        state.mpris = tl_mpris_new(config->player);
        set_text(&state.track.title, "Waiting for music");
        set_text(&state.track.artist, "Play a song in Spotify, VLC, or another MPRIS player");
        set_text(&state.message, "Waiting for a song...");
        if (state.loader) run_loop(&state, &terminal, &problem);
        else problem = "Cannot start the lyrics thread.";
    }
    /* Stop the loader first: it may be waiting for a request to finish. */
    tl_loader_free(state.loader);
    tl_terminal_close(&terminal);
    const int stop = tl_stop_signal();
    tl_signals_restore(&signals);

    tl_mpris_free(state.mpris);
    tl_playback_clock_free(&state.clock);
    tl_track_free(&state.track);
    tl_lyrics_free(&state.lyrics);
    tl_str_free(&state.lyrics_key);
    tl_str_free(&state.status);
    tl_str_free(&state.message);
    tl_str_free(&state.playback_error);
    tl_str_free(&state.notice);
    if (problem) {
        set_text(error, problem);
        return -1;
    }
    return stop ? 128 + stop : 0;
}
