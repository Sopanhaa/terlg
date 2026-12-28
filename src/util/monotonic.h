#ifndef TL_UTIL_MONOTONIC_H
#define TL_UTIL_MONOTONIC_H

/* Seconds on a clock that never jumps. */
double tl_monotonic_seconds(void);
void tl_sleep_seconds(double seconds);

#endif
