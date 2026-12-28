#include "util/monotonic.h"

#include <time.h>

double tl_monotonic_seconds(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1e9;
}

void tl_sleep_seconds(double seconds) {
    if (!(seconds > 0)) return;
    struct timespec delay;
    delay.tv_sec = (time_t)seconds;
    delay.tv_nsec = (long)((seconds - (double)delay.tv_sec) * 1e9);
    nanosleep(&delay, NULL);
}
