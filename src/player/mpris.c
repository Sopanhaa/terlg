#include "player/mpris.h"
#include "player/playback_clock.h"
#include "util/monotonic.h"
#include "util/text.h"

#include <dbus/dbus.h>
#include <stdlib.h>
#include <string.h>

#define NAME_PREFIX "org.mpris.MediaPlayer2."
#define OBJECT_PATH "/org/mpris/MediaPlayer2"
#define PLAYER_INTERFACE "org.mpris.MediaPlayer2.Player"
/* A helper that knows which player was used last, and stands in for it. */
#define DAEMON "playerctld"
#define DAEMON_INTERFACE "com.github.altdesktop.playerctld"
#define ANY_PLAYER "%any"
#define REQUEST_SECONDS 2.0
#define MICROSECONDS 1000000.0

struct tl_mpris {
    tl_str selection;
    DBusConnection *bus;
};

/* One user-level request, which may need several calls. */
typedef struct {
    DBusConnection *bus;
    double deadline;
    bool timed_out;
    tl_str *error;
} request;

/* The properties of a player that this program uses. */
typedef struct {
    bool has_metadata;
    bool can_play;
    bool can_go_next;
    bool can_go_previous;
    tl_player_sample sample;
} properties;

void tl_player_sample_free(tl_player_sample *sample) {
    tl_track_free(&sample->track);
    tl_str_free(&sample->status);
}

tl_mpris *tl_mpris_new(const char *selection) {
    tl_mpris *mpris = tl_alloc_zeroed(1, sizeof *mpris);
    tl_str_append_c(&mpris->selection, selection);
    return mpris;
}

static void disconnect(tl_mpris *mpris) {
    if (!mpris->bus) return;
    dbus_connection_close(mpris->bus);
    dbus_connection_unref(mpris->bus);
    mpris->bus = NULL;
}

void tl_mpris_free(tl_mpris *mpris) {
    if (!mpris) return;
    disconnect(mpris);
    tl_str_free(&mpris->selection);
    free(mpris);
}

static bool begin(tl_mpris *mpris, request *call, tl_str *error) {
    if (mpris->bus && !dbus_connection_get_is_connected(mpris->bus)) disconnect(mpris);
    if (!mpris->bus) {
        /* Leave SIGPIPE alone: it is inherited by the processes we start. */
        dbus_connection_set_change_sigpipe(FALSE);
        DBusError problem = DBUS_ERROR_INIT;
        mpris->bus = dbus_bus_get_private(DBUS_BUS_SESSION, &problem);
        if (!mpris->bus) {
            tl_str_clear(error);
            tl_str_appendf(error, "Could not connect to the D-Bus session bus: %s",
                           dbus_error_is_set(&problem) ? problem.message : "unknown error");
            dbus_error_free(&problem);
            return false;
        }
        dbus_connection_set_exit_on_disconnect(mpris->bus, FALSE);
    }
    /* Discard replies that arrived after their call had timed out. */
    dbus_connection_read_write(mpris->bus, 0);
    for (DBusMessage *old; (old = dbus_connection_pop_message(mpris->bus));) dbus_message_unref(old);
    *call = (request){.bus = mpris->bus, .deadline = tl_monotonic_seconds() + REQUEST_SECONDS, .error = error};
    return true;
}

/* Sends message, which this function releases, and waits for the reply.
 * Returns NULL when there is none. */
static DBusMessage *send_message(request *call, DBusMessage *message) {
    if (!message) return NULL;
    const double remaining = call->deadline - tl_monotonic_seconds();
    DBusMessage *reply = NULL;
    if (remaining <= 0) {
        call->timed_out = true;
    } else {
        DBusError problem = DBUS_ERROR_INIT;
        /* Never start a player just by asking about it. */
        dbus_message_set_auto_start(message, FALSE);
        reply = dbus_connection_send_with_reply_and_block(call->bus, message, (int)(remaining * 1000) + 1, &problem);
        if (dbus_error_has_name(&problem, DBUS_ERROR_NO_REPLY) && tl_monotonic_seconds() >= call->deadline)
            call->timed_out = true;
        dbus_error_free(&problem);
    }
    dbus_message_unref(message);
    return reply;
}

/* Calls org.freedesktop.DBus.Properties. property is NULL for GetAll. */
static DBusMessage *get_properties(request *call, const char *bus_name, const char *interface, const char *property) {
    DBusMessage *message =
        dbus_message_new_method_call(bus_name, OBJECT_PATH, DBUS_INTERFACE_PROPERTIES, property ? "Get" : "GetAll");
    if (message) {
        dbus_message_append_args(message, DBUS_TYPE_STRING, &interface, DBUS_TYPE_INVALID);
        if (property) dbus_message_append_args(message, DBUS_TYPE_STRING, &property, DBUS_TYPE_INVALID);
    }
    return send_message(call, message);
}

/* Enters the variant at iter. Returns the type of its value. */
static int open_variant(DBusMessageIter *iter, DBusMessageIter *value) {
    if (dbus_message_iter_get_arg_type(iter) != DBUS_TYPE_VARIANT) return DBUS_TYPE_INVALID;
    dbus_message_iter_recurse(iter, value);
    return dbus_message_iter_get_arg_type(value);
}

static tl_sv read_text(DBusMessageIter *value) {
    const int type = dbus_message_iter_get_arg_type(value);
    const char *text = "";
    if (type == DBUS_TYPE_STRING || type == DBUS_TYPE_OBJECT_PATH) dbus_message_iter_get_basic(value, &text);
    return tl_sv_c(text);
}

static void set_trimmed(tl_str *out, DBusMessageIter *value) {
    tl_str_set(out, tl_trim(read_text(value)));
}

/* Reads text, or a list of texts joined with commas. */
static void set_joined(tl_str *out, DBusMessageIter *value) {
    if (dbus_message_iter_get_arg_type(value) != DBUS_TYPE_ARRAY) {
        set_trimmed(out, value);
        return;
    }
    DBusMessageIter item;
    tl_str joined = {0};
    dbus_message_iter_recurse(value, &item);
    for (bool first = true; dbus_message_iter_get_arg_type(&item) == DBUS_TYPE_STRING; first = false) {
        if (!first) tl_str_append_c(&joined, ", ");
        tl_str_append(&joined, read_text(&item));
        dbus_message_iter_next(&item);
    }
    tl_str_set(out, tl_trim(tl_str_sv(&joined)));
    tl_str_free(&joined);
}

static bool read_boolean(DBusMessageIter *value) {
    dbus_bool_t result = FALSE;
    if (dbus_message_iter_get_arg_type(value) == DBUS_TYPE_BOOLEAN) dbus_message_iter_get_basic(value, &result);
    return result != FALSE;
}

/* Reads microseconds as seconds. The specification asks for a signed 64-bit
 * integer, but players also send other types. */
static double read_seconds(DBusMessageIter *value) {
    DBusBasicValue raw;
    double number = -1;
    switch (dbus_message_iter_get_arg_type(value)) {
    case DBUS_TYPE_INT64: dbus_message_iter_get_basic(value, &raw); number = (double)raw.i64; break;
    case DBUS_TYPE_UINT64: dbus_message_iter_get_basic(value, &raw); number = (double)raw.u64; break;
    case DBUS_TYPE_INT32: dbus_message_iter_get_basic(value, &raw); number = raw.i32; break;
    case DBUS_TYPE_UINT32: dbus_message_iter_get_basic(value, &raw); number = raw.u32; break;
    case DBUS_TYPE_DOUBLE: dbus_message_iter_get_basic(value, &raw); number = raw.dbl; break;
    case DBUS_TYPE_STRING:
        if (!tl_parse_double(tl_trim(read_text(value)), &number)) number = -1;
        break;
    default: break;
    }
    return isfinite(number) && number >= 0 ? number / MICROSECONDS : TL_UNKNOWN_POSITION;
}

/* Calls visit for every entry of the a{sv} dictionary at iter. */
static void read_dictionary(DBusMessageIter *iter, properties *out,
                            void (*visit)(tl_sv name, DBusMessageIter *value, properties *out)) {
    if (dbus_message_iter_get_arg_type(iter) != DBUS_TYPE_ARRAY) return;
    DBusMessageIter entry, field, value;
    dbus_message_iter_recurse(iter, &entry);
    for (; dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_DICT_ENTRY; dbus_message_iter_next(&entry)) {
        dbus_message_iter_recurse(&entry, &field);
        const tl_sv name = read_text(&field);
        dbus_message_iter_next(&field);
        if (open_variant(&field, &value) != DBUS_TYPE_INVALID) visit(name, &value, out);
    }
}

static void read_metadata_entry(tl_sv name, DBusMessageIter *value, properties *out) {
    tl_track *track = &out->sample.track;
    out->has_metadata = true;
    if (tl_sv_eq_c(name, "xesam:title")) {
        set_trimmed(&track->title, value);
    } else if (tl_sv_eq_c(name, "xesam:artist")) {
        set_joined(&track->artist, value);
    } else if (tl_sv_eq_c(name, "xesam:album")) {
        set_trimmed(&track->album, value);
    } else if (tl_sv_eq_c(name, "mpris:trackid")) {
        set_trimmed(&track->track_id, value);
    } else if (tl_sv_eq_c(name, "mpris:length")) {
        const double duration = read_seconds(value);
        track->duration = isfinite(duration) ? duration : 0;
    }
}

static void read_property(tl_sv name, DBusMessageIter *value, properties *out) {
    if (tl_sv_eq_c(name, "Metadata")) read_dictionary(value, out, read_metadata_entry);
    else if (tl_sv_eq_c(name, "PlaybackStatus")) set_trimmed(&out->sample.status, value);
    else if (tl_sv_eq_c(name, "CanPlay")) out->can_play = read_boolean(value);
    else if (tl_sv_eq_c(name, "CanGoNext")) out->can_go_next = read_boolean(value);
    else if (tl_sv_eq_c(name, "CanGoPrevious")) out->can_go_previous = read_boolean(value);
}

static bool read_properties(request *call, const char *bus_name, properties *out) {
    *out = (properties){.sample.position = TL_UNKNOWN_POSITION};
    DBusMessage *reply = get_properties(call, bus_name, PLAYER_INTERFACE, NULL);
    if (!reply) return false;
    DBusMessageIter iter;
    if (dbus_message_iter_init(reply, &iter)) read_dictionary(&iter, out, read_property);
    dbus_message_unref(reply);
    return true;
}

/* Asked for separately: some players only keep this property up to date. */
static double read_position(request *call, const char *bus_name) {
    DBusMessage *reply = get_properties(call, bus_name, PLAYER_INTERFACE, "Position");
    if (!reply) return TL_UNKNOWN_POSITION;
    DBusMessageIter iter, value;
    double position = TL_UNKNOWN_POSITION;
    if (dbus_message_iter_init(reply, &iter) && open_variant(&iter, &value) != DBUS_TYPE_INVALID)
        position = read_seconds(&value);
    dbus_message_unref(reply);
    return position;
}

/* Adds the players in an array of bus names that are not listed yet. */
static void add_names(tl_strs *names, DBusMessageIter *iter) {
    if (dbus_message_iter_get_arg_type(iter) != DBUS_TYPE_ARRAY) return;
    DBusMessageIter item;
    dbus_message_iter_recurse(iter, &item);
    for (; dbus_message_iter_get_arg_type(&item) == DBUS_TYPE_STRING; dbus_message_iter_next(&item)) {
        const tl_sv bus_name = read_text(&item);
        if (!tl_sv_at(bus_name, 0, NAME_PREFIX)) continue;
        const tl_sv name = tl_sv_sub(bus_name, strlen(NAME_PREFIX), TL_NPOS);
        bool listed = false;
        for (size_t i = 0; !listed && i < names->len; ++i) listed = tl_sv_eq(tl_str_sv(&names->items[i]), name);
        if (!listed) tl_strs_push(names, name);
    }
}

/* Lists every player, most recently used first if playerctld is running. */
static bool list_names(request *call, tl_strs *names) {
    DBusMessageIter iter, value;
    DBusMessage *reply = send_message(
        call, dbus_message_new_method_call(DBUS_SERVICE_DBUS, DBUS_PATH_DBUS, DBUS_INTERFACE_DBUS, "ListNames"));
    if (!reply) {
        tl_str_set(call->error, tl_sv_c("The D-Bus session bus did not respond."));
        return false;
    }
    tl_strs running = {0};
    if (dbus_message_iter_init(reply, &iter)) add_names(&running, &iter);
    dbus_message_unref(reply);

    for (size_t i = 0; i < running.len; ++i) {
        if (!tl_sv_eq_c(tl_str_sv(&running.items[i]), DAEMON)) continue;
        reply = get_properties(call, NAME_PREFIX DAEMON, DAEMON_INTERFACE, "PlayerNames");
        if (!reply) continue;
        if (dbus_message_iter_init(reply, &iter) && open_variant(&iter, &value) == DBUS_TYPE_ARRAY)
            add_names(names, &value);
        dbus_message_unref(reply);
    }
    for (size_t i = 0; i < running.len; ++i) {
        const tl_sv name = tl_str_sv(&running.items[i]);
        bool listed = false;
        for (size_t j = 0; !listed && j < names->len; ++j) listed = tl_sv_eq(tl_str_sv(&names->items[j]), name);
        if (!listed) tl_strs_push(names, name);
    }
    tl_strs_free(&running);
    return true;
}

static bool is_daemon(const tl_str *name) {
    return tl_sv_eq_c(tl_str_sv(name), DAEMON);
}

/* Whether a name is this player or one of its instances. */
static bool is_named(const tl_str *player, tl_sv name) {
    const tl_sv text = tl_str_sv(player);
    return tl_sv_eq(tl_sv_sub(text, 0, name.len), name) && (text.len == name.len || text.data[name.len] == '.');
}

/* Splits "vlc, %any" into names. An empty selection means "%any". */
static tl_strs read_selection(tl_sv selection) {
    tl_strs names = {0};
    for (size_t start = 0, end; start < selection.len; start = end + 1) {
        end = tl_sv_find(selection, ",", start);
        if (end == TL_NPOS) end = selection.len;
        const tl_sv name = tl_trim(tl_sv_sub(selection, start, end - start));
        if (name.len) tl_strs_push(&names, name);
    }
    if (!selection.len) tl_strs_push(&names, tl_sv_c(ANY_PLAYER));
    return names;
}

/* Whether the wanted item selects a player. "%any" leaves out the players that
 * other items name, so that those keep their own place in the order. */
static bool is_selected(const tl_str *player, const tl_strs *wanted, size_t item) {
    if (!tl_sv_eq_c(tl_str_sv(&wanted->items[item]), ANY_PLAYER)) return is_named(player, tl_str_sv(&wanted->items[item]));
    if (is_daemon(player)) return false;
    for (size_t i = 0; i < wanted->len; ++i) {
        if (is_named(player, tl_str_sv(&wanted->items[i]))) return false;
    }
    return true;
}

/* Tries to do something with one player. Returns false to try the next. */
typedef bool (*attempt_fn)(request *call, const char *bus_name, properties *player, const void *context);

static bool try_player(request *call, const tl_str *name, attempt_fn attempt, const void *context) {
    tl_str bus_name = {0};
    tl_str_append_c(&bus_name, NAME_PREFIX);
    tl_str_append(&bus_name, tl_str_sv(name));
    properties player;
    const bool done = read_properties(call, tl_str_c(&bus_name), &player) &&
                      attempt(call, tl_str_c(&bus_name), &player, context);
    tl_player_sample_free(&player.sample);
    tl_str_free(&bus_name);
    return done;
}

/* Offers the selected players in order until one of them succeeds. */
static bool with_player(tl_mpris *mpris, attempt_fn attempt, const void *context, tl_str *error) {
    request call;
    tl_strs names = {0};
    if (!begin(mpris, &call, error) || !list_names(&call, &names)) return false;
    tl_strs wanted = read_selection(tl_str_sv(&mpris->selection));
    bool done = false, found = false;
    for (size_t item = 0; item < wanted.len; ++item) {
        for (size_t i = 0; !done && !call.timed_out && i < names.len; ++i) {
            if (!is_selected(&names.items[i], &wanted, item)) continue;
            found = true;
            done = try_player(&call, &names.items[i], attempt, context);
        }
    }
    tl_strs_free(&wanted);
    tl_strs_free(&names);
    if (!done)
        tl_str_set(error, tl_sv_c(call.timed_out ? "The music player did not respond within 2 seconds."
                                  : found        ? "No player could handle this command"
                                                 : "No players found"));
    return done;
}

static bool take_sample(request *call, const char *bus_name, properties *player, const void *context) {
    tl_player_sample *sample = *(tl_player_sample *const *)context;
    if (!player->can_play || !player->has_metadata) return false;
    player->sample.position = read_position(call, bus_name);
    if (call->timed_out) return false;
    /* "vlc.instance7" is an instance of "vlc". */
    const tl_sv name = tl_sv_c(bus_name + strlen(NAME_PREFIX));
    tl_str_set(&player->sample.track.player, tl_sv_sub(name, 0, tl_sv_find(name, ".", 0)));
    *sample = player->sample;
    player->sample = (tl_player_sample){0};
    return true;
}

bool tl_mpris_read(tl_mpris *mpris, tl_player_sample *sample, tl_str *error) {
    if (!with_player(mpris, take_sample, &sample, error)) return false;
    if (sample->track.title.len) return true;
    tl_player_sample_free(sample);
    tl_str_set(error, tl_sv_c("No song is currently playing."));
    return false;
}

static bool send_command(request *call, const char *bus_name, properties *player, const void *context) {
    const tl_command command = *(const tl_command *)context;
    const char *method = "PlayPause";
    bool allowed = player->can_play;
    if (command == TL_COMMAND_NEXT) {
        method = "Next";
        allowed = player->can_go_next;
    } else if (command == TL_COMMAND_PREVIOUS) {
        method = "Previous";
        allowed = player->can_go_previous;
    }
    if (!allowed) return false;
    DBusMessage *reply = send_message(call, dbus_message_new_method_call(bus_name, OBJECT_PATH, PLAYER_INTERFACE, method));
    if (reply) dbus_message_unref(reply);
    return reply != NULL;
}

bool tl_mpris_command(tl_mpris *mpris, tl_command command, tl_str *error) {
    return with_player(mpris, send_command, &command, error);
}

bool tl_mpris_list(tl_mpris *mpris, tl_strs *names, tl_str *error) {
    request call;
    tl_strs all = {0};
    *names = (tl_strs){0};
    if (!begin(mpris, &call, error) || !list_names(&call, &all)) return false;
    for (size_t i = 0; i < all.len; ++i) {
        if (!is_daemon(&all.items[i])) tl_strs_push(names, tl_str_sv(&all.items[i]));
    }
    tl_strs_free(&all);
    return true;
}
