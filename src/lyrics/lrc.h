#ifndef TL_LYRICS_LRC_H
#define TL_LYRICS_LRC_H

#include "util/str.h"

typedef struct {
    double time; /* seconds */
    tl_str text;
} tl_timed_line;

/* Lines ordered by time. A zeroed list is empty. */
typedef struct {
    tl_timed_line *items;
    size_t len;
    size_t cap;
} tl_timed_lines;

/* Parses "[mm:ss.xxx]text" lines. Text without timestamps is ignored, and
 * documents that expand to an unreasonable size give an empty list. */
tl_timed_lines tl_parse_lrc(tl_sv text);
void tl_timed_lines_free(tl_timed_lines *lines);
void tl_timed_lines_push(tl_timed_lines *lines, double time, tl_sv text);

/* Index of the last line at or before position, or -1. */
int tl_active_line(const tl_timed_lines *lines, double position);

#endif
