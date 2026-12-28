#include "util/process.h"
#include "util/monotonic.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAXIMUM_OUTPUT ((size_t)(8 * 1024 * 1024 + 4096))
#define MAXIMUM_ERROR ((size_t)(64 * 1024))

static void close_fd(int *fd) {
    if (*fd >= 0) close(*fd);
    *fd = -1;
}

static void set_error(tl_process_result *result, const char *context, int code) {
    tl_str_clear(&result->error);
    tl_str_appendf(&result->error, "%s: %s", context, strerror(code));
}

/* Reads what is ready. Returns false when the text would exceed its limit. */
static bool read_available(int *fd, tl_str *text, size_t limit) {
    if (*fd < 0) return true;
    char buffer[8192];
    /* Bound each pass so a continuously writing process cannot starve cancellation. */
    for (int attempt = 0; attempt < 32; ++attempt) {
        const ssize_t size = read(*fd, buffer, sizeof buffer);
        if (size > 0) {
            if (text->len + (size_t)size > limit) return false;
            tl_str_append(text, tl_sv_n(buffer, (size_t)size));
        } else if (size == 0) {
            close_fd(fd);
            break;
        } else if (errno != EINTR) {
            if (errno != EAGAIN && errno != EWOULDBLOCK) close_fd(fd);
            break;
        }
    }
    return true;
}

static bool executable_file(const char *path) {
    struct stat info;
    return access(path, X_OK) == 0 && stat(path, &info) == 0 && S_ISREG(info.st_mode);
}

bool tl_find_command(const char *name, tl_str *path) {
    tl_str_clear(path);
    if (!*name) return false;
    if (strchr(name, '/')) {
        if (!executable_file(name)) return false;
        tl_str_append_c(path, name);
        return true;
    }
    const char *environment = getenv("PATH");
    const tl_sv search = tl_sv_c(environment ? environment : "/bin:/usr/bin");
    for (size_t start = 0;;) {
        const size_t end = tl_sv_find(search, ":", start);
        const tl_sv directory = tl_sv_sub(search, start, end == TL_NPOS ? end : end - start);
        tl_str_clear(path);
        tl_str_append(path, directory.len ? directory : tl_sv_c("."));
        tl_str_push(path, '/');
        tl_str_append_c(path, name);
        if (executable_file(tl_str_c(path))) return true;
        if (end == TL_NPOS) break;
        start = end + 1;
    }
    tl_str_clear(path);
    return false;
}

bool tl_command_exists(const char *name) {
    tl_str path = {0};
    const bool found = tl_find_command(name, &path);
    tl_str_free(&path);
    return found;
}

/* Starts argv in its own process group. Returns 0 or an errno value. */
static int spawn(pid_t *child, char **argv, int output, int error) {
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    int status = posix_spawn_file_actions_init(&actions);
    if (status) return status;
    status = posix_spawnattr_init(&attributes);
    if (status) {
        posix_spawn_file_actions_destroy(&actions);
        return status;
    }
    /* The pipe descriptors themselves are close-on-exec. */
    status = posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    if (!status) status = posix_spawn_file_actions_adddup2(&actions, output, STDOUT_FILENO);
    if (!status) status = posix_spawn_file_actions_adddup2(&actions, error, STDERR_FILENO);
    if (!status) status = posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
    if (!status) status = posix_spawnattr_setpgroup(&attributes, 0);
    if (!status) status = posix_spawnp(child, argv[0], &actions, &attributes, argv, environ);
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attributes);
    return status;
}

/* Collects output until the child ends, or kills its process group. */
static void supervise(tl_process_result *result, pid_t child, int *output, int *error, double timeout,
                      const tl_cancel *cancel) {
    const double deadline = tl_monotonic_seconds() + timeout;
    int status = 0;
    bool exited = false, killed = false;
    while (!exited || *output >= 0 || *error >= 0) {
        const bool output_fits = read_available(output, &result->output, MAXIMUM_OUTPUT);
        const bool too_much = !output_fits || !read_available(error, &result->error, MAXIMUM_ERROR);
        const bool cancelled = tl_cancelled(cancel);
        if (cancelled || too_much || tl_monotonic_seconds() >= deadline) {
            result->cancelled = cancelled;
            result->timed_out = !cancelled && !too_much;
            kill(-child, SIGKILL);
            killed = true;
        }
        if (!exited) {
            const pid_t waited = waitpid(child, &status, WNOHANG);
            exited = waited == child || (waited < 0 && errno != EINTR);
        }
        if (killed) {
            while (!exited) exited = waitpid(child, &status, 0) >= 0 || errno != EINTR;
            /* Every writer in the process group is gone; keep what it wrote. */
            read_available(output, &result->output, MAXIMUM_OUTPUT);
            read_available(error, &result->error, MAXIMUM_ERROR);
            if (too_much) {
                tl_str_clear(&result->error);
                tl_str_append_c(&result->error, "Subprocess output exceeded its size limit.");
            }
            return;
        }
        if (exited && *output < 0 && *error < 0) break;
        struct pollfd fds[] = {{*output, POLLIN, 0}, {*error, POLLIN, 0}};
        poll(fds, 2, 20);
    }
    if (WIFEXITED(status)) result->exit_code = WEXITSTATUS(status);
    else if (WIFSIGNALED(status)) result->exit_code = 128 + WTERMSIG(status);
}

tl_process_result tl_run_process(const tl_sv *args, size_t count, double timeout, const tl_cancel *cancel) {
    tl_process_result result = {.exit_code = -1};
    if (!count || !args[0].len) {
        tl_str_append_c(&result.error, "No subprocess command supplied.");
        return result;
    }
    for (size_t i = 0; i < count; ++i) {
        if (memchr(args[i].data, '\0', args[i].len)) {
            tl_str_append_c(&result.error, "A subprocess argument contains a null byte.");
            return result;
        }
    }
    if (tl_cancelled(cancel)) {
        result.cancelled = true;
        return result;
    }
    if (!isfinite(timeout) || timeout <= 0) {
        result.timed_out = true;
        return result;
    }

    int output[2] = {-1, -1}, error[2] = {-1, -1};
    tl_strs copies = {0};
    char **argv = tl_alloc_zeroed(count + 1, sizeof *argv);
    for (size_t i = 0; i < count; ++i) {
        tl_str copy = tl_str_copy(args[i]);
        if (!copy.data) tl_str_push(&copy, '\0');
        tl_strs_push_owned(&copies, copy);
        argv[i] = copy.data;
    }

    if (pipe2(output, O_CLOEXEC) != 0 || pipe2(error, O_CLOEXEC) != 0) {
        set_error(&result, "Could not create a subprocess pipe", errno);
    } else {
        pid_t child = -1;
        const int status = spawn(&child, argv, output[1], error[1]);
        if (status) {
            set_error(&result, argv[0], status);
        } else {
            close_fd(&output[1]);
            close_fd(&error[1]);
            fcntl(output[0], F_SETFL, O_NONBLOCK);
            fcntl(error[0], F_SETFL, O_NONBLOCK);
            supervise(&result, child, &output[0], &error[0], timeout, cancel);
        }
    }

    for (int i = 0; i < 2; ++i) {
        close_fd(&output[i]);
        close_fd(&error[i]);
    }
    free(argv);
    tl_strs_free(&copies);
    return result;
}

void tl_process_result_free(tl_process_result *result) {
    tl_str_free(&result->output);
    tl_str_free(&result->error);
}
