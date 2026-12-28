#ifndef TL_UI_TEXT_LAYOUT_H
#define TL_UI_TEXT_LAYOUT_H

#include "util/str.h"

#include <stdint.h>

/*
 * Text measured in terminal cells. Everything passes through here before it is
 * drawn: control and invisible formatting characters become spaces and invalid
 * UTF-8 becomes U+FFFD, so metadata and lyrics cannot control the terminal.
 */
typedef struct {
    char text[5]; /* UTF-8, NUL-terminated */
    uint32_t code;
    int width;
} tl_glyph;

typedef struct {
    tl_glyph *items;
    size_t len;
    size_t cap;
} tl_glyphs;

tl_glyphs tl_glyphs_read(tl_sv text);
void tl_glyphs_free(tl_glyphs *glyphs);
tl_str tl_glyphs_join(const tl_glyphs *glyphs, size_t begin, size_t end);

int tl_display_width(tl_sv text);
/* The start of text that fits in width cells, optionally marked with an ellipsis. */
tl_str tl_clip_text(tl_sv text, int width, bool ellipsis);
/* Breaks text at spaces. Always gives at least one line. */
tl_strs tl_wrap_text(tl_sv text, int width);

#endif
