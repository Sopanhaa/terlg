#ifndef TL_UTIL_PROCESS_H
#define TL_UTIL_PROCESS_H

#include "util/cancel.h"
#include "util/str.h"

typedef struct {
    int exit_code; /* -1 when the process did not finish by itself */
    tl_str output;
    tl_str error;
    bool timed_out;
    bool cancelled;
} tl_process_result;

/* Runs a command directly, never through a shell, and captures its output.
 * The whole process group is killed on timeout or cancellation. */
tl_process_result tl_run_process(const tl_sv *args, size_t count, double timeout, const tl_cancel *cancel);
void tl_process_result_free(tl_process_result *result);

/* Finds an executable in PATH. On success the caller frees *path; on failure
 * it is empty. *path must be a valid string beforehand. */
bool tl_find_command(const char *name, tl_str *path);
bool tl_command_exists(const char *name);

#endif
