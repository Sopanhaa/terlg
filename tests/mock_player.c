/*
 * A fake MPRIS player for tests.
 *
 * Usage: mock_player NAME [SETTING=VALUE]...
 *
 * Owns org.mpris.MediaPlayer2.NAME and prints "ready". Settings: title, artist
 * (repeatable), album, status, position and length (microseconds), length_text
 * (a wrongly typed length), trackid, log (a file that receives method names),
 * control=0 (refuses commands), metadata=0 (has none), hang=1 (never replies).
 */
#include <dbus/dbus.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PLAYER_INTERFACE "org.mpris.MediaPlayer2.Player"

static int setting_count;
static char **settings;

/* The value of the setting after *index, or NULL. Advances *index past it. */
static const char *next_setting(const char *name, int *index) {
    const size_t len = strlen(name);
    while (*index < setting_count) {
        const char *setting = settings[(*index)++];
        if (strncmp(setting, name, len) == 0 && setting[len] == '=') return setting + len + 1;
    }
    return NULL;
}

static const char *setting(const char *name) {
    int index = 0;
    return next_setting(name, &index);
}

static bool enabled(const char *name) {
    const char *value = setting(name);
    return !value || strcmp(value, "0") != 0;
}

static void append_variant(DBusMessageIter *out, const char *signature, const void *value) {
    DBusMessageIter variant;
    dbus_message_iter_open_container(out, DBUS_TYPE_VARIANT, signature, &variant);
    dbus_message_iter_append_basic(&variant, signature[0], value);
    dbus_message_iter_close_container(out, &variant);
}

static void append_entry(DBusMessageIter *dictionary, const char *name, const char *signature, const void *value) {
    DBusMessageIter entry;
    dbus_message_iter_open_container(dictionary, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &name);
    append_variant(&entry, signature, value);
    dbus_message_iter_close_container(dictionary, &entry);
}

static void append_text(DBusMessageIter *dictionary, const char *name, const char *value) {
    if (value) append_entry(dictionary, name, "s", &value);
}

static void append_microseconds(DBusMessageIter *dictionary, const char *name, const char *value) {
    if (!value) return;
    const dbus_int64_t number = strtoll(value, NULL, 10);
    append_entry(dictionary, name, "x", &number);
}

static void append_artists(DBusMessageIter *dictionary) {
    const char *name = "xesam:artist", *artist;
    DBusMessageIter entry, variant, list;
    dbus_message_iter_open_container(dictionary, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &name);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "as", &variant);
    dbus_message_iter_open_container(&variant, DBUS_TYPE_ARRAY, "s", &list);
    for (int index = 0; (artist = next_setting("artist", &index));)
        dbus_message_iter_append_basic(&list, DBUS_TYPE_STRING, &artist);
    dbus_message_iter_close_container(&variant, &list);
    dbus_message_iter_close_container(&entry, &variant);
    dbus_message_iter_close_container(dictionary, &entry);
}

static void append_metadata_value(DBusMessageIter *out) {
    DBusMessageIter variant, dictionary;
    dbus_message_iter_open_container(out, DBUS_TYPE_VARIANT, "a{sv}", &variant);
    dbus_message_iter_open_container(&variant, DBUS_TYPE_ARRAY, "{sv}", &dictionary);
    if (enabled("metadata")) {
        const char *track = setting("trackid");
        if (track) append_entry(&dictionary, "mpris:trackid", "o", &track);
        append_microseconds(&dictionary, "mpris:length", setting("length"));
        append_text(&dictionary, "mpris:length", setting("length_text"));
        append_text(&dictionary, "xesam:title", setting("title"));
        append_text(&dictionary, "xesam:album", setting("album"));
        if (setting("artist")) append_artists(&dictionary);
    }
    dbus_message_iter_close_container(&variant, &dictionary);
    dbus_message_iter_close_container(out, &variant);
}

static dbus_int64_t position(void) {
    const char *value = setting("position");
    return value ? strtoll(value, NULL, 10) : 0;
}

static const char *status(void) {
    const char *value = setting("status");
    return value ? value : "Playing";
}

static void reply_all(DBusMessage *reply) {
    static const char *const controls[] = {"CanControl", "CanPlay", "CanPause", "CanGoNext", "CanGoPrevious"};
    const dbus_bool_t control = enabled("control");
    const dbus_int64_t now = position();
    const char *name = "Metadata", *playback = status();
    DBusMessageIter out, dictionary, entry;
    dbus_message_iter_init_append(reply, &out);
    dbus_message_iter_open_container(&out, DBUS_TYPE_ARRAY, "{sv}", &dictionary);
    append_entry(&dictionary, "PlaybackStatus", "s", &playback);
    append_entry(&dictionary, "Position", "x", &now);
    for (size_t i = 0; i < sizeof controls / sizeof *controls; ++i)
        append_entry(&dictionary, controls[i], "b", &control);
    dbus_message_iter_open_container(&dictionary, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &name);
    append_metadata_value(&entry);
    dbus_message_iter_close_container(&dictionary, &entry);
    dbus_message_iter_close_container(&out, &dictionary);
}

static bool reply_property(DBusMessage *reply, const char *name) {
    const dbus_bool_t control = enabled("control");
    const dbus_int64_t now = position();
    const char *playback = status();
    DBusMessageIter out;
    dbus_message_iter_init_append(reply, &out);
    if (strcmp(name, "Position") == 0) append_variant(&out, "x", &now);
    else if (strcmp(name, "PlaybackStatus") == 0) append_variant(&out, "s", &playback);
    else if (strcmp(name, "Metadata") == 0) append_metadata_value(&out);
    else if (strncmp(name, "Can", 3) == 0) append_variant(&out, "b", &control);
    else return false;
    return true;
}

static void log_command(const char *name) {
    const char *path = setting("log");
    FILE *file = path ? fopen(path, "a") : NULL;
    if (!file) return;
    fprintf(file, "%s\n", name);
    fclose(file);
}

static DBusHandlerResult handle(DBusConnection *bus, DBusMessage *message, void *data) {
    (void)data;
    if (dbus_message_get_type(message) != DBUS_MESSAGE_TYPE_METHOD_CALL) return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    if (setting("hang")) return DBUS_HANDLER_RESULT_HANDLED;
    DBusMessage *reply = dbus_message_new_method_return(message);
    const char *interface = "", *name = "";
    if (dbus_message_has_interface(message, PLAYER_INTERFACE)) {
        log_command(dbus_message_get_member(message));
    } else if (dbus_message_is_method_call(message, DBUS_INTERFACE_PROPERTIES, "GetAll")) {
        dbus_message_get_args(message, NULL, DBUS_TYPE_STRING, &interface, DBUS_TYPE_INVALID);
        reply_all(reply);
    } else if (!dbus_message_is_method_call(message, DBUS_INTERFACE_PROPERTIES, "Get") ||
               !dbus_message_get_args(message, NULL, DBUS_TYPE_STRING, &interface, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID) ||
               !reply_property(reply, name)) {
        dbus_message_unref(reply);
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    dbus_connection_send(bus, reply, NULL);
    dbus_message_unref(reply);
    return DBUS_HANDLER_RESULT_HANDLED;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fputs("usage: mock_player NAME [SETTING=VALUE]...\n", stderr);
        return 2;
    }
    settings = argv + 2;
    setting_count = argc - 2;
    char name[256];
    snprintf(name, sizeof name, "org.mpris.MediaPlayer2.%s", argv[1]);
    DBusError error = DBUS_ERROR_INIT;
    DBusConnection *bus = dbus_bus_get(DBUS_BUS_SESSION, &error);
    if (!bus || dbus_bus_request_name(bus, name, DBUS_NAME_FLAG_DO_NOT_QUEUE, &error) != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER) {
        fprintf(stderr, "mock_player: %s\n", dbus_error_is_set(&error) ? error.message : "name is taken");
        return 1;
    }
    dbus_connection_add_filter(bus, handle, NULL, NULL);
    puts("ready");
    fflush(stdout);
    while (dbus_connection_read_write_dispatch(bus, -1)) {}
    return 0;
}
