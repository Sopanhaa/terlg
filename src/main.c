#include "app.h"
#include "config/config.h"
#include "player/mpris.h"
#include "util/process.h"
#include "util/text.h"
#include "version.h"

#include <limits.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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

/* Prints the running players, or why they cannot be found. */
static void print_players(void) {
    tl_mpris *mpris = tl_mpris_new("");
    tl_strs names;
    tl_str error = {0};
    if (!tl_mpris_list(mpris, &names, &error)) {
        printf("  [WARN]       MPRIS players: %s\n", tl_str_c(&error));
    } else if (!names.len) {
        puts("  [INFO]       MPRIS players: none active (start a player such as Spotify, VLC, or Firefox)");
    } else {
        printf("  [OK]         MPRIS players: ");
        for (size_t i = 0; i < names.len; ++i) printf("%s%s", i ? ", " : "", tl_str_c(&names.items[i]));
        putchar('\n');
    }
    tl_strs_free(&names);
    tl_str_free(&error);
    tl_mpris_free(mpris);
}

static int run_check(const char *path) {
    puts("TERLG Installation & Dependency Check\n"
         "  Version:     " TERLG_VERSION);
    print_executable(path);
    const bool has_curl = check_dependency("curl");
    print_players();
    const char *term = getenv("TERM");
    const bool interactive = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    printf("  [INFO]       Terminal: TERM=%s, TTY=%s, UTF-8=%s\n", term && *term ? term : "(unset)",
           interactive ? "yes" : "no", MB_CUR_MAX > 1 ? "yes" : "no");
    if (!has_curl) {
        puts("Status: FAILED \u2014 install missing dependencies (curl); see README.md.");
        return 1;
    }
    puts("Status: OK \u2014 all required runtime dependencies are available.");
    return 0;
}

/* Runs the interface. Returns the exit status, or -1 with *error set. */
static int run_app(const tl_config *config, tl_str *error) {
    if (!tl_command_exists("curl")) {
        tl_str_append_c(error, "curl is missing. Install it first; see README.md.");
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
