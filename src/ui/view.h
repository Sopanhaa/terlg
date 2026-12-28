#ifndef TL_UI_VIEW_H
#define TL_UI_VIEW_H

#include "lyrics/lyrics.h"
#include "ui/terminal.h"

/* Everything shown on the screen. */
typedef struct {
    const tl_track *track;
    const tl_lyrics *lyrics;
    double position; /* or TL_UNKNOWN_POSITION */
    double offset;
    tl_sv status;
    tl_sv message; /* shown instead of lyrics unless empty */
    tl_sv notice;  /* temporary text in the status line */
    bool overview;
    int scroll; /* first row shown, or -1 to follow the current lyric */
} tl_view;

/* Where the body ended up, for the next scroll command. */
typedef struct {
    int start;
    int maximum;
} tl_viewport;

/* The lyric that is current, or -1. */
int tl_view_active_line(const tl_view *view);

/* Redraws the screen. Returns false when the terminal cannot be written. */
bool tl_view_draw(const tl_view *view, const tl_terminal *terminal, tl_viewport *viewport);

#endif
