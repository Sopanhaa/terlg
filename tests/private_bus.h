#ifndef TL_TESTS_PRIVATE_BUS_H
#define TL_TESTS_PRIVATE_BUS_H

/*
 * An isolated D-Bus session bus with fake players, so that tests never see or
 * control the user's real players. Everything is removed when the test exits.
 */
#include "test.h"

#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAXIMUM_BUS_PROCESSES 16
#define SKIPPED 77

static struct {
    char directory[64];
    const char *mock_player;
    pid_t processes[MAXIMUM_BUS_PROCESSES]; /* the daemon is the first one */
    int count;
} private_bus;

static inline void bus_path(char *path, size_t size, const char *name) {
    snprintf(path, size, "%s/%s", private_bus.directory, name);
}

/* Stops the player or daemon with this index. */
static inline void bus_stop(int index) {
    if (private_bus.processes[index] <= 0) return;
    kill(private_bus.processes[index], SIGKILL);
    waitpid(private_bus.processes[index], NULL, 0);
    private_bus.processes[index] = 0;
}

static inline void bus_remove(void) {
    char path[128];
    while (private_bus.count) bus_stop(--private_bus.count);
    bus_path(path, sizeof path, "bus.conf");
    unlink(path);
    bus_path(path, sizeof path, "socket");
    unlink(path);
    rmdir(private_bus.directory);
}

/* Starts a program and waits for its first line of output. Returns its index,
 * or -1 when it cannot run. */
static inline int bus_spawn(char *const *argv, char *line, size_t size) {
    int output[2];
    CHECK(private_bus.count < MAXIMUM_BUS_PROCESSES && pipe2(output, O_CLOEXEC) == 0, "prepare bus process");
    const pid_t child = fork();
    CHECK(child >= 0, "start bus process");
    if (child == 0) {
        dup2(output[1], STDOUT_FILENO);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(output[1]);
    FILE *file = fdopen(output[0], "r");
    const bool started = file && fgets(line, (int)size, file);
    if (file) fclose(file);
    if (!started) {
        waitpid(child, NULL, 0);
        return -1;
    }
    line[strcspn(line, "\n")] = '\0';
    private_bus.processes[private_bus.count] = child;
    return private_bus.count++;
}

/* Starts the bus, or ends the test as skipped without dbus-daemon. */
static inline void bus_start(const char *mock_player) {
    char directory[] = "/tmp/terlg-bus-XXXXXX", config[128], option[160], address[512];
    CHECK(mkdtemp(directory), "create bus directory");
    memcpy(private_bus.directory, directory, sizeof directory);
    private_bus.mock_player = mock_player;
    atexit(bus_remove);
    bus_path(config, sizeof config, "bus.conf");
    FILE *file = fopen(config, "w");
    CHECK(file, "write bus configuration");
    fprintf(file,
            "<!DOCTYPE busconfig PUBLIC \"-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN\"\n"
            " \"http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd\">\n"
            "<busconfig><type>session</type><listen>unix:path=%s/socket</listen><auth>EXTERNAL</auth>"
            "<policy context=\"default\"><allow send_destination=\"*\" eavesdrop=\"true\"/>"
            "<allow eavesdrop=\"true\"/><allow own=\"*\"/></policy></busconfig>\n", directory);
    fclose(file);
    snprintf(option, sizeof option, "--config-file=%s", config);
    char *const argv[] = {"dbus-daemon", option, "--nofork", "--print-address", NULL};
    if (bus_spawn(argv, address, sizeof address) < 0) {
        puts("SKIPPED: dbus-daemon is not available.");
        exit(SKIPPED);
    }
    setenv("DBUS_SESSION_BUS_ADDRESS", address, 1);
}

/* Starts a fake player: bus_player("vlc", "title=Song", NULL). Returns its
 * index for bus_stop(). */
__attribute__((sentinel)) static inline int bus_player(const char *name, ...) {
    char *argv[16] = {(char *)private_bus.mock_player, (char *)name};
    char line[64];
    int count = 2;
    va_list settings;
    va_start(settings, name);
    while (count < 15 && (argv[count] = va_arg(settings, char *))) ++count;
    va_end(settings);
    argv[count] = NULL;
    const int index = bus_spawn(argv, line, sizeof line);
    CHECK(index >= 0 && strcmp(line, "ready") == 0, "start fake player");
    return index;
}

#endif
