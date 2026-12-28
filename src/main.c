#include "app.h"
#include "config/config.h"
#include "util/process.h"
#include "util/text.h"
#include "version.h"

#include <limits.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *const dependencies[] = {"playerctl", "curl"};
#define DEPENDENCY_COUNT (sizeof dependencies / sizeof *dependencies)

static const char *program_name(const char *path) {
    if (!path) return TL_APP_NAME;
    const char *slash = strrchr(path, '/');
    const char *name = slash ? slash + 1 : path;
    return *name ? name : TL_APP_NAME;
}

static void print_help(const char *program) {
    printf("Terminal Lyrics (" TL_APP_NAME " " TERLG_VERSION ") \u2014 C17 Linux lyrics viewer\n\n"
           "Usage: %s [OPTIONS]\n\n"
           "Options:\n"
           "  --player NAME      Choose an MPRIS player, e.g. brave, spotify, or vlc\n"
           "  --refresh SECONDS  Playback polling interval (default 0.5; minimum 0.1)\n"
           "  --offset SECONDS   Positive values advance the lyrics (default 0)\n"
           "  --check            Check runtime dependencies and installation status\n"
           "  -V, --version      Show version information\n"
           "  -h, --help         Show this help\n\n"
           "Keys: q quit, Space play/pause, n/b next/previous, Tab switch view,\n"
           "      arrows scroll, f follow, ]/[ adjust timing, 0 reset timing.\n", program);
}

static void print_executable(const char *fallback) {
    char path[PATH_MAX];
    const ssize_t length = readlink("/proc/self/exe", path, sizeof path - 1);
    if (length > 0) path[length] = '\0';
    printf("  Executable:  %s\n", length > 0 ? path : fallback && *fallback ? fallback : TL_APP_NAME);
}

/* Prints where a command is and its version. Returns whether it exists. */
static bool check_dependency(const char *name) {
    tl_str path = {0};
    if (!tl_find_command(name, &path)) {
        printf("  [MISSING]    %s (not found in PATH)\n", name);
        return false;
    }
    const tl_sv args[] = {tl_str_sv(&path), tl_sv_c("--version")};
    tl_process_result probe = tl_run_process(args, 2, 2.0, NULL);
    printf("  [OK]         %s: %s", name, tl_str_c(&path));
    if (probe.exit_code == 0) {
        const tl_sv output = tl_str_sv(&probe.output);
        const tl_sv version = tl_trim(tl_sv_sub(output, 0, tl_sv_find_any(output, "\r\n", 0)));
        if (version.len) printf(" (%.*s)", (int)version.len, version.data);
    }
    putchar('\n');
    tl_process_result_free(&probe);
    tl_str_free(&path);
    return true;
}

static void print_players(void) {
    const tl_sv args[] = {tl_sv_c("playerctl"), tl_sv_c("--list-all")};
    tl_process_result result = tl_run_process(args, 2, 2.0, NULL);
    tl_strs lines = {0};
    if (result.exit_code == 0) lines = tl_split_lines(tl_trim(tl_str_sv(&result.output)));
    const char *before = "  [OK]         MPRIS players: ";
    for (size_t i = 0; i < lines.len; ++i) {
        const tl_sv name = tl_trim(tl_str_sv(&lines.items[i]));
        if (!name.len) continue;
        printf("%s%.*s", before, (int)name.len, name.data);
        before = ", ";
    }
    puts(lines.len ? "" : "  [INFO]       MPRIS players: none active (start a player such as Spotify, VLC, or Firefox)");
    tl_strs_free(&lines);
    tl_process_result_free(&result);
}

static int run_check(const char *path) {
    puts("TERLG Installation & Dependency Check\n"
         "  Version:     " TERLG_VERSION);
    print_executable(path);
    bool available[DEPENDENCY_COUNT], all_available = true;
    for (size_t i = 0; i < DEPENDENCY_COUNT; ++i) {
        available[i] = check_dependency(dependencies[i]);
        all_available = all_available && available[i];
    }
    if (available[0]) print_players();
    const char *term = getenv("TERM");
    const bool interactive = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    printf("  [INFO]       Terminal: TERM=%s, TTY=%s, UTF-8=%s\n", term && *term ? term : "(unset)",
           interactive ? "yes" : "no", MB_CUR_MAX > 1 ? "yes" : "no");
    if (!all_available) {
        puts("Status: FAILED \u2014 install missing dependencies (playerctl, curl); see README.md.");
        return 1;
    }
    puts("Status: OK \u2014 all required runtime dependencies are available.");
    return 0;
}

/* Runs the interface. Returns the exit status, or -1 with *error set. */
static int run_app(const tl_config *config, tl_str *error) {
    for (size_t i = 0; i < DEPENDENCY_COUNT; ++i) {
        if (tl_command_exists(dependencies[i])) continue;
        tl_str_appendf(error, "%s is missing. Install it first; see README.md.", dependencies[i]);
        return -1;
    }
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
        tl_str_append_c(error, "Run Terminal Lyrics in an interactive terminal.");
        return -1;
    }
    return tl_app_run(config, error);
}

int main(int argc, char **argv) {
    /* Numbers keep the "C" format, so "0.5" works in every locale. */
    setlocale(LC_CTYPE, "");
    const char *path = argc > 0 ? argv[0] : NULL;
    const char *program = program_name(path);
    tl_config config;
    tl_str error = {0};
    int status = -1;
    switch (tl_config_parse(argc, argv, &config, &error)) {
    case TL_ACTION_HELP: print_help(program); status = 0; break;
    case TL_ACTION_VERSION: puts(TL_APP_NAME " " TERLG_VERSION); status = 0; break;
    case TL_ACTION_CHECK: status = run_check(path); break;
    case TL_ACTION_RUN: status = run_app(&config, &error); break;
    case TL_ACTION_ERROR: break;
    }
    if (status < 0) {
        fprintf(stderr, "%s: %s\n", program, tl_str_c(&error));
        status = 1;
    }
    tl_str_free(&error);
    return status;
}
