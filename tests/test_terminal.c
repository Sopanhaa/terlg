/* Runs the real program in a pseudo-terminal with fake playerctl and curl. */
#include "test.h"
#include "util/monotonic.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#define MAXIMUM_OUTPUT ((size_t)4 * 1024 * 1024)

/* A temporary directory holding the fake commands. */
typedef struct {
    char directory[64];
    tl_str playerctl;
    tl_str curl;
    tl_str command_log;
} fixture;

typedef enum { MONOCHROME = 1, EXTREME = 2, PAUSED = 4, NO_PLAYER = 8 } session_option;

typedef struct {
    int master;
    int slave;
    pid_t child;
    bool exited;
    int status;
    struct termios original;
    tl_str output;
} session;

/* Global so that a failed check can still clean up, through atexit(). */
static fixture files;
static session app = {.master = -1, .slave = -1};

static tl_str path_in_fixture(const char *name) {
    tl_str path = {0};
    tl_str_appendf(&path, "%s/%s", files.directory, name);
    return path;
}

static void write_script(const tl_str *path, const char *text) {
    FILE *file = fopen(tl_str_c(path), "w");
    CHECK(file && fputs(text, file) >= 0 && fclose(file) == 0, "Cannot write terminal fixture");
    CHECK(chmod(tl_str_c(path), 0700) == 0, "Cannot make terminal fixture executable");
}

static void close_session(void) {
    if (app.child > 0 && !app.exited) {
        kill(app.child, SIGKILL);
        while (waitpid(app.child, &app.status, 0) < 0 && errno == EINTR) {}
    }
    if (app.slave >= 0) close(app.slave);
    if (app.master >= 0) close(app.master);
    tl_str_free(&app.output);
    app = (session){.master = -1, .slave = -1};
}

static void clean_up(void) {
    close_session();
    if (!files.directory[0]) return;
    unlink(tl_str_c(&files.playerctl));
    unlink(tl_str_c(&files.curl));
    unlink(tl_str_c(&files.command_log));
    rmdir(files.directory);
    tl_str_free(&files.playerctl);
    tl_str_free(&files.curl);
    tl_str_free(&files.command_log);
}

static void create_fixture(void) {
    char directory[] = "/tmp/terlg-terminal-test-XXXXXX";
    CHECK(mkdtemp(directory), "Cannot create terminal test fixtures");
    memcpy(files.directory, directory, sizeof directory);
    files.playerctl = path_in_fixture("playerctl");
    files.curl = path_in_fixture("curl");
    files.command_log = path_in_fixture("commands");
    write_script(&files.playerctl,
        "#!/bin/sh\n"
        "if [ \"${1-}\" = '--player' ]; then\n"
        "  [ \"${2-}\" = 'fixture' ] || exit 9\n"
        "  shift 2\n"
        "fi\n"
        "if [ \"${TL_TEST_NO_PLAYER-}\" = 1 ]; then exit 1; fi\n"
        "case \"${1-}\" in\n"
        "  metadata)\n"
        "    [ \"${2-}\" = '--format' ] || exit 8\n"
        "    position=1500000; duration=120000000; status=Playing\n"
        "    if [ \"${TL_TEST_EXTREME-}\" = 1 ]; then position=1e308; duration=1e308; fi\n"
        "    if [ \"${TL_TEST_PAUSED-}\" = 1 ]; then status=Paused; fi\n"
        "    printf '%s\\037%s\\037%s\\037%s\\037%s\\037%s\\037%s\\037%s\\n' "
        "'Fixture Song' 'Fixture Artist' 'Fixture Album' 'fixture' \"$status\" "
        "\"$position\" \"$duration\" '/fixture/track'\n"
        "    ;;\n"
        "  play-pause|next|previous) printf '%s\\n' \"$1\" >> \"$TL_TEST_COMMAND_LOG\" ;;\n"
        "  *) exit 7 ;;\n"
        "esac\n");

    tl_str script = {0};
    tl_str_append_c(&script,
        "#!/bin/sh\n"
        "duration='\"duration\":120,'\n"
        "if [ \"${TL_TEST_EXTREME-}\" = 1 ]; then duration=; fi\n"
        "printf '%s%s%s\\n200' '[{\"id\":1,\"trackName\":\"Fixture Song\",\"artistName\":\"Fixture Artist\","
        "\"albumName\":\"Fixture Album\",' \"$duration\" '\"syncedLyrics\":\"");
    for (int line = 0; line < 40; ++line)
        tl_str_appendf(&script, "%s[00:%02d.00]Fixture lyric %02d", line ? "\\n" : "", line, line);
    tl_str_append_c(&script, "\"}]'\n");
    write_script(&files.curl, tl_str_c(&script));
    tl_str_free(&script);
}

static void resize(unsigned short rows, unsigned short columns) {
    const struct winsize size = {.ws_row = rows, .ws_col = columns};
    CHECK(ioctl(app.master, TIOCSWINSZ, &size) == 0, "Cannot resize pseudo-terminal");
}

static void set_flag(const char *name, bool enabled) {
    if (enabled) setenv(name, "1", 1);
    else unsetenv(name);
}

/* Runs in the child process. */
static _Noreturn void run_program(const char *binary, const char *path, int options) {
    const bool extreme = options & EXTREME;
    if (setsid() == -1 || ioctl(app.slave, TIOCSCTTY, 0) == -1 || tcsetpgrp(app.slave, getpgrp()) == -1) _exit(120);
    for (int descriptor = STDIN_FILENO; descriptor <= STDERR_FILENO; ++descriptor) {
        if (dup2(app.slave, descriptor) == -1) _exit(121);
    }
    close(app.master);
    if (app.slave > STDERR_FILENO) close(app.slave);
    setenv("PATH", path, 1);
    setenv("TERM", "xterm-256color", 1);
    setenv("LC_ALL", "C.UTF-8", 1);
    setenv("TL_TEST_COMMAND_LOG", tl_str_c(&files.command_log), 1);
    set_flag("TL_TEST_EXTREME", extreme);
    set_flag("TL_TEST_PAUSED", options & PAUSED);
    set_flag("TL_TEST_NO_PLAYER", options & NO_PLAYER);
    set_flag("NO_COLOR", options & MONOCHROME);
    execl(binary, binary, "--player", "fixture", "--refresh", extreme ? "1e308" : "0.1", "--offset",
          extreme ? "1e308" : "0", (char *)NULL);
    _exit(122);
}

static void open_session(const char *binary, int options) {
    app.master = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC | O_NONBLOCK);
    CHECK(app.master >= 0 && grantpt(app.master) == 0 && unlockpt(app.master) == 0, "Cannot open a pseudo-terminal");
    app.slave = open(ptsname(app.master), O_RDWR | O_NOCTTY | O_CLOEXEC);
    CHECK(app.slave >= 0 && tcgetattr(app.slave, &app.original) == 0, "Cannot open pseudo-terminal slave");
    app.original.c_iflag |= ICRNL;
    app.original.c_oflag |= OPOST;
    app.original.c_lflag |= ECHO | ICANON | ISIG;
    app.original.c_cc[VINTR] = 3;
    app.original.c_cc[VMIN] = 1;
    app.original.c_cc[VTIME] = 0;
    CHECK(tcsetattr(app.slave, TCSANOW, &app.original) == 0, "Cannot set pseudo-terminal attributes");
    resize(24, 120);
    const char *system_path = getenv("PATH");
    tl_str path = {0};
    tl_str_appendf(&path, "%s:%s", files.directory, system_path ? system_path : "/usr/bin:/bin");
    app.child = fork();
    CHECK(app.child >= 0, "Cannot fork terminal app");
    if (app.child == 0) run_program(binary, tl_str_c(&path), options);
    tl_str_free(&path);
}

/* Collects output for a moment and notices when the program ends. */
static void pump(void) {
    struct pollfd descriptor = {app.master, POLLIN, 0};
    CHECK(poll(&descriptor, 1, 20) >= 0 || errno == EINTR, "Cannot poll terminal output");
    for (;;) {
        char buffer[16384];
        const ssize_t count = read(app.master, buffer, sizeof buffer);
        if (count > 0) {
            tl_str_append(&app.output, tl_sv_n(buffer, (size_t)count));
            CHECK(app.output.len <= MAXIMUM_OUTPUT, "Terminal app produced excessive output");
        } else if (count == 0 || errno != EINTR) {
            CHECK(count == 0 || errno == EAGAIN || errno == EIO, "Cannot read terminal output");
            break;
        }
    }
    if (app.exited) return;
    const pid_t waited = waitpid(app.child, &app.status, WNOHANG);
    CHECK(waited >= 0 || errno == EINTR, "Cannot inspect terminal child status");
    app.exited = waited == app.child;
}

static void send_keys(const char *keys) {
    const size_t len = strlen(keys);
    CHECK(write(app.master, keys, len) == (ssize_t)len, "Cannot write terminal keys");
}

/* Waits for text to be drawn after a position in the output. */
static void expect_after(const char *text, size_t after) {
    const double deadline = tl_monotonic_seconds() + 3;
    while (tl_sv_find(tl_str_sv(&app.output), text, after) == TL_NPOS) {
        CHECK(tl_monotonic_seconds() < deadline, text);
        CHECK(!app.exited, text);
        pump();
    }
}

static void expect(const char *text) {
    expect_after(text, 0);
}

static void key_expect(const char *keys, const char *text) {
    const size_t after = app.output.len;
    send_keys(keys);
    expect_after(text, after);
}

static void expect_quiet(double seconds) {
    const size_t before = app.output.len;
    const double deadline = tl_monotonic_seconds() + seconds;
    while (tl_monotonic_seconds() < deadline) pump();
    CHECK(app.output.len == before, "Unchanged paused playback caused redundant terminal redraws");
}

static void expect_raw_input(void) {
    struct termios current;
    CHECK(tcgetattr(app.slave, &current) == 0 && !(current.c_lflag & (ICANON | ECHO)) && !(current.c_oflag & OPOST),
          "App did not enable immediate unechoed input");
}

static void expect_commands(void) {
    const double deadline = tl_monotonic_seconds() + 3;
    for (;;) {
        char commands[256] = "";
        FILE *file = fopen(tl_str_c(&files.command_log), "r");
        if (file) {
            commands[fread(commands, 1, sizeof commands - 1, file)] = '\0';
            fclose(file);
        }
        if (strstr(commands, "play-pause\nnext\nprevious\n")) return;
        CHECK(tl_monotonic_seconds() < deadline, "Playback shortcuts did not reach playerctl");
        pump();
    }
}

/* Waits for the program to end, and checks that it restored the terminal. */
static void finish_session(int expected_status) {
    const double deadline = tl_monotonic_seconds() + 3;
    while (!app.exited) {
        CHECK(tl_monotonic_seconds() < deadline, "Terminal app did not quit promptly");
        pump();
    }
    pump();
    CHECK(WIFEXITED(app.status) && WEXITSTATUS(app.status) == expected_status, "Unexpected terminal app exit status");
    CHECK(contains(&app.output, "\x1b[?1049h") && contains(&app.output, "\x1b[?25l"), "App did not enter terminal display mode");
    CHECK(contains(&app.output, "\x1b[?25h") && contains(&app.output, "\x1b[?1049l"), "App did not restore cursor/alternate screen");
    struct termios restored;
    CHECK(tcgetattr(app.slave, &restored) == 0, "Cannot inspect restored terminal attributes");
    CHECK(restored.c_iflag == app.original.c_iflag && restored.c_oflag == app.original.c_oflag &&
              restored.c_cflag == app.original.c_cflag && restored.c_lflag == app.original.c_lflag &&
              memcmp(restored.c_cc, app.original.c_cc, sizeof restored.c_cc) == 0 &&
              cfgetispeed(&restored) == cfgetispeed(&app.original) &&
              cfgetospeed(&restored) == cfgetospeed(&app.original), "Terminal input settings were not restored");
    close_session();
}

static void test_keys_and_resizing(const char *binary) {
    open_session(binary, 0);
    expect("Fixture lyric 00");
    expect("Fixture Song");
    /* The artist is drawn in two color segments, so inspect the stable suffix. */
    expect("Fixture Artist");
    expect_raw_input();
    key_expect("\t", "Now playing");
    expect("Fixture Album");
    key_expect("\x1b[Z", "Fixture lyric 00");
    key_expect("\x1b[6~", " / 40");
    key_expect("\x1b[F", "Fixture lyric 39");
    key_expect("\x1b[H", "Fixture lyric 00");
    key_expect("\x1b[B", " / 40");
    key_expect("\x1b[C", "Now playing");
    key_expect("\x1b[D", "Fixture lyric");
    key_expect("1", "Now playing");
    key_expect("2", "Fixture lyric");
    key_expect("f+", "Lyrics +0.25s");
    key_expect("-", "Synced lyrics");
    key_expect("]", "Lyrics +0.25s");
    key_expect("[", "Synced lyrics");
    key_expect("=", "Lyrics +0.25s");
    key_expect("0", "Synced lyrics");
    send_keys(" nb");
    expect_commands();
    size_t after = app.output.len;
    resize(6, 20);
    expect_after("Please make", after);
    after = app.output.len;
    resize(28, 120);
    expect_after("Fixture lyric", after);
    send_keys("q");
    finish_session(0);
}

static void test_monochrome_and_interrupt(const char *binary) {
    open_session(binary, MONOCHROME);
    expect("Fixture lyric 01");
    CHECK(contains(&app.output, "\x1b[7m"), "Monochrome mode must visibly select the active lyric");
    CHECK(!contains(&app.output, "\x1b[38;5;"), "Monochrome mode must not use colors");
    send_keys("\x03");
    finish_session(128 + SIGINT);
}

static void test_termination(const char *binary) {
    open_session(binary, 0);
    expect("Fixture lyric 00");
    CHECK(kill(app.child, SIGTERM) == 0, "Cannot signal terminal app");
    finish_session(128 + SIGTERM);
}

static void test_no_player(const char *binary) {
    open_session(binary, NO_PLAYER);
    expect("Waiting for music");
    expect("No active music player found.");
    expect_quiet(0.25);
    send_keys("q");
    finish_session(0);
}

static void test_paused(const char *binary) {
    open_session(binary, PAUSED);
    expect("Fixture lyric 00");
    expect_quiet(0.35);
    send_keys("q");
    finish_session(0);
}

static void test_extreme_numbers(const char *binary) {
    open_session(binary, EXTREME);
    expect("Fixture lyric 39");
    key_expect("+", "Fixture lyric 39");
    key_expect("0", "Fixture lyric 39");
    send_keys("q");
    finish_session(0);
}

int main(int argc, char **argv) {
    CHECK(argc == 2 && access(argv[1], X_OK) == 0, "usage: test_terminal PATH_TO_TERLG");
    atexit(clean_up);
    create_fixture();
    test_keys_and_resizing(argv[1]);
    test_monochrome_and_interrupt(argv[1]);
    test_termination(argv[1]);
    test_no_player(argv[1]);
    test_paused(argv[1]);
    test_extreme_numbers(argv[1]);
    puts("Offline terminal loading, keyboard, resize, and signal cleanup tests passed.");
    return 0;
}
