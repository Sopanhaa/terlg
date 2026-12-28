#include "test.h"
#include "util/monotonic.h"
#include "util/process.h"

#include <pthread.h>

static tl_process_result run(double timeout, const tl_cancel *cancel, tl_sv command, tl_sv first, tl_sv second) {
    const tl_sv args[] = {command, first, second};
    return tl_run_process(args, 3, timeout, cancel);
}

static tl_process_result shell(double timeout, const tl_cancel *cancel, const char *script) {
    return run(timeout, cancel, LIT("/bin/sh"), LIT("-c"), tl_sv_c(script));
}

static void *cancel_soon(void *cancel) {
    tl_sleep_seconds(0.03);
    tl_cancel_set(cancel, true);
    return NULL;
}

int main(void) {
    CHECK(tl_command_exists("sh"), "sh should be found in PATH");
    CHECK(!tl_command_exists("/tmp"), "a directory is not an executable file");
    CHECK(!tl_command_exists("") && !tl_command_exists("terlg-nonexistent-command"), "missing executable found");

    tl_process_result result = run(2, NULL, LIT("/bin/printf"), LIT("%s"), LIT("$(echo unsafe); 'hello' & literal"));
    CHECK(result.exit_code == 0, "printf failed");
    CHECK(tl_sv_eq_c(tl_str_sv(&result.output), "$(echo unsafe); 'hello' & literal"), "arguments must not pass through a shell");
    tl_process_result_free(&result);

    result = shell(2, NULL, "printf output; printf error >&2; exit 7");
    CHECK(result.exit_code == 7 && tl_sv_eq_c(tl_str_sv(&result.output), "output") &&
              tl_sv_eq_c(tl_str_sv(&result.error), "error"), "stdout/stderr or exit status was lost");
    tl_process_result_free(&result);

    result = shell(2, NULL, "kill -TERM $$");
    CHECK(result.exit_code == 128 + 15, "termination by signal is reported");
    tl_process_result_free(&result);

    const tl_sv missing = LIT("terlg-nonexistent-command");
    result = tl_run_process(&missing, 1, 2, NULL);
    CHECK(result.exit_code != 0 && result.error.len, "missing executable must report an error");
    tl_process_result_free(&result);
    result = tl_run_process(NULL, 0, 2, NULL);
    CHECK(result.exit_code != 0, "empty command succeeded");
    tl_process_result_free(&result);
    result = run(2, NULL, LIT("/bin/printf"), LIT("a\0b"), LIT(""));
    CHECK(result.exit_code != 0 && contains(&result.error, "null byte"), "null bytes must not silently truncate arguments");
    tl_process_result_free(&result);

    double start = tl_monotonic_seconds();
    result = shell(0.06, NULL, "sleep 10");
    CHECK(result.timed_out && result.exit_code != 0, "subprocess timeout failed");
    CHECK(tl_monotonic_seconds() - start < 1, "timeout waited for a descendant process");
    tl_process_result_free(&result);

    tl_cancel *cancel = tl_cancel_new();
    pthread_t canceller;
    CHECK(pthread_create(&canceller, NULL, cancel_soon, cancel) == 0, "start cancelling thread");
    start = tl_monotonic_seconds();
    result = shell(10, cancel, "sleep 10");
    pthread_join(canceller, NULL);
    CHECK(result.cancelled && result.exit_code != 0, "subprocess cancellation failed");
    CHECK(tl_monotonic_seconds() - start < 1, "cancellation waited for a descendant process");
    tl_process_result_free(&result);
    result = run(2, cancel, LIT("/bin/printf"), LIT("must not run"), LIT(""));
    CHECK(result.cancelled && !result.output.len, "already cancelled process was launched");
    tl_process_result_free(&result);
    tl_cancel_unref(cancel);

    result = shell(3, NULL, "head -c 8500000 /dev/zero");
    CHECK(result.exit_code != 0 && contains(&result.error, "size limit"), "unbounded subprocess output was accepted");
    tl_process_result_free(&result);
    puts("Process tests passed.");
    return 0;
}
