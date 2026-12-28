#include "ui/view.h"
#include "ui/text_layout.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

typedef enum {
    STYLE_TEXT,
    STYLE_MUTED,
    STYLE_ARTIST,
    STYLE_ARTIST_END,
    STYLE_PILL,
    STYLE_SELECTED,
    STYLE_CURRENT,
    STYLE_RULE
} style;

/* Collects one frame so that it reaches the terminal in one write. */
typedef struct {
    const tl_terminal *terminal;
    int height;
    int width;
    tl_str output;
} canvas;

/* Screen positions that depend only on the size of the terminal. */
typedef struct {
    int left;
    int width;
    bool compact;
} layout;

static int min_int(int a, int b) {
    return a < b ? a : b;
}

static int max_int(int a, int b) {
    return a > b ? a : b;
}

static int clamp_int(int value, int low, int high) {
    return max_int(low, min_int(value, high));
}

static void append_style(canvas *screen, style kind) {
    tl_str *out = &screen->output;
    tl_str_append_c(out, "\x1b[0m");
    if (!screen->terminal->color) {
        if (kind == STYLE_SELECTED || kind == STYLE_CURRENT) tl_str_append_c(out, "\x1b[7m");
    } else if (screen->terminal->colors256) {
        static const int foreground[] = {255, 245, 140, 175, 252, 255, 255, 241};
        const int background = kind == STYLE_PILL ? 239 : kind == STYLE_CURRENT ? 242 : 235;
        tl_str_appendf(out, "\x1b[38;5;%dm\x1b[48;5;%dm", foreground[kind], background);
    } else if (kind == STYLE_CURRENT || kind == STYLE_SELECTED) {
        tl_str_append_c(out, "\x1b[30;47m");
    } else if (kind == STYLE_ARTIST || kind == STYLE_ARTIST_END) {
        tl_str_append_c(out, "\x1b[35;40m");
    } else {
        tl_str_append_c(out, "\x1b[37;40m");
    }
}

/* Draws text at a zero-based position, clipped to the screen. */
static void put(canvas *screen, int row, int column, tl_sv text, style kind, bool bold) {
    /* Filling the last cell would scroll the screen. */
    const int available = screen->width - column - (row == screen->height - 1 ? 1 : 0);
    if (row < 0 || row >= screen->height || column < 0 || column >= screen->width || available < 1) return;
    tl_str_appendf(&screen->output, "\x1b[%d;%dH", row + 1, column + 1);
    append_style(screen, kind);
    if (bold) tl_str_append_c(&screen->output, "\x1b[1m");
    tl_str clipped = tl_clip_text(text, available, false);
    tl_str_append(&screen->output, tl_str_sv(&clipped));
    tl_str_free(&clipped);
}

static bool finish(canvas *screen) {
    tl_str_append_c(&screen->output, "\x1b[0m");
    const bool written = tl_terminal_write(tl_str_sv(&screen->output));
    tl_str_free(&screen->output);
    return written;
}

static tl_sv or_default(tl_sv text, const char *fallback) {
    return text.len ? text : tl_sv_c(fallback);
}

static void append_time(tl_str *out, double position) {
    if (!isfinite(position) || position < 0) {
        tl_str_append_c(out, "--:--");
        return;
    }
    char label[64]; /* Keeps absurd positions from filling the screen. */
    if (snprintf(label, sizeof label, "%02.0f:%02d", floor(position / 60), (int)fmod(position, 60)) < 0) return;
    tl_str_append_c(out, label);
}

static void append_rule(tl_str *out, int width) {
    for (int i = 0; i < width; ++i) tl_str_append_c(out, "\u2500");
}

/* Returns the number of rows used. */
static int draw_title(canvas *screen, const layout *area, int row, tl_sv title) {
    const int limit = screen->height >= 24 ? 2 : 1;
    tl_strs lines = tl_wrap_text(title, area->width);
    const int count = min_int((int)lines.len, limit);
    for (int i = 0; i < count; ++i) {
        tl_str *line = &lines.items[i];
        if (i == limit - 1 && (int)lines.len > limit) {
            tl_str_append_c(line, " \u2026");
            tl_str clipped = tl_clip_text(tl_str_sv(line), area->width, true);
            tl_str_free(line);
            *line = clipped;
        }
        put(screen, row + i, area->left, tl_str_sv(line), STYLE_TEXT, true);
    }
    tl_strs_free(&lines);
    return count;
}

/* Draws the artist in two colors that change at a space near the middle. */
static void draw_artist(canvas *screen, const layout *area, int row, tl_sv artist) {
    tl_str text = {0};
    tl_str_append_c(&text, "Song by ");
    tl_str_append(&text, or_default(artist, "Unknown artist"));
    tl_str clipped = tl_clip_text(tl_str_sv(&text), area->width, true);
    tl_glyphs glyphs = tl_glyphs_read(tl_str_sv(&clipped));
    const int half = max_int(8, tl_display_width(tl_str_sv(&clipped)) / 2);
    size_t split = 0;
    int used = 0;
    for (size_t i = 0; i < glyphs.len && used < half; ++i) {
        if (glyphs.items[i].code == ' ') split = i + 1;
        used += glyphs.items[i].width;
    }
    tl_str first = tl_glyphs_join(&glyphs, 0, split), rest = tl_glyphs_join(&glyphs, split, glyphs.len);
    put(screen, row, area->left, tl_str_sv(&first), STYLE_ARTIST, false);
    put(screen, row, area->left + tl_display_width(tl_str_sv(&first)), tl_str_sv(&rest), STYLE_ARTIST_END, false);
    tl_str_free(&first);
    tl_str_free(&rest);
    tl_glyphs_free(&glyphs);
    tl_str_free(&clipped);
    tl_str_free(&text);
}

/* Draws "Overview" and "Lyrics" with one selected. */
static void draw_tabs(canvas *screen, const layout *area, int row, bool tall, bool overview) {
    static const char *const labels[] = {" Overview ", " Lyrics "};
    int column = area->left;
    for (int i = 0; i < 2; ++i) {
        const bool selected = overview == (i == 0);
        const style kind = selected ? STYLE_SELECTED : STYLE_PILL;
        const int width = (int)tl_sv_c(labels[i]).len;
        tl_str line = {0};
        if (tall) {
            tl_str_append_c(&line, "\u256d");
            append_rule(&line, width);
            tl_str_append_c(&line, "\u256e");
            put(screen, row, column, tl_str_sv(&line), kind, selected);
            tl_str_clear(&line);
            tl_str_appendf(&line, "\u2502%s\u2502", labels[i]);
            put(screen, row + 1, column, tl_str_sv(&line), kind, selected);
            tl_str_clear(&line);
            tl_str_append_c(&line, "\u2570");
            append_rule(&line, width);
            tl_str_append_c(&line, "\u256f");
            put(screen, row + 2, column, tl_str_sv(&line), kind, selected);
        } else {
            tl_str_appendf(&line, selected ? "(%s)" : " %s ", labels[i]);
            put(screen, row, column, tl_str_sv(&line), kind, selected);
        }
        tl_str_free(&line);
        column += width + 4;
    }
}

/* The wrapped rows of the scrolling area and the lyric each belongs to. */
typedef struct {
    int width;
    tl_strs rows;
    int *owners;
    size_t cap;
} body;

static void add_text(body *content, int owner, tl_sv text) {
    tl_strs lines = tl_wrap_text(text, content->width);
    for (size_t i = 0; i < lines.len; ++i) {
        content->owners = tl_grow(content->owners, content->rows.len, &content->cap, sizeof *content->owners);
        content->owners[content->rows.len] = owner;
        tl_strs_push_owned(&content->rows, lines.items[i]);
        lines.items[i] = (tl_str){0};
    }
    tl_strs_free(&lines);
}

static void add_property(body *content, const char *name, tl_sv value) {
    tl_str line = {0};
    tl_str_appendf(&line, "%-10s", name);
    tl_str_append(&line, value);
    add_text(content, -1, tl_str_sv(&line));
    tl_str_free(&line);
}

static void add_overview(body *content, const tl_view *view) {
    const tl_lyrics *lyrics = view->lyrics;
    tl_str text = {0};
    add_text(content, -1, tl_sv_c("Now playing"));
    add_text(content, -1, tl_sv_n("", 0));
    add_property(content, "Status", or_default(view->status, "Stopped"));
    append_time(&text, view->position);
    add_property(content, "Position", tl_str_sv(&text));
    add_property(content, "Player", or_default(tl_str_sv(&view->track->player), "MPRIS"));
    add_property(content, "Album", or_default(tl_str_sv(&view->track->album), "Unknown album"));
    tl_str_clear(&text);
    if (lyrics->synced.len) tl_str_appendf(&text, "%zu synchronized lines", lyrics->synced.len);
    else tl_str_appendf(&text, "%zu plain text lines", lyrics->plain.len);
    add_property(content, "Lyrics", tl_str_sv(&text));
    if (view->message.len) {
        add_text(content, -1, tl_sv_n("", 0));
        add_text(content, -1, view->message);
    }
    tl_str_free(&text);
}

static body read_body(const tl_view *view, int width) {
    const tl_lyrics *lyrics = view->lyrics;
    body content = {.width = width};
    if (view->overview) {
        add_overview(&content, view);
    } else if (view->message.len || !tl_lyrics_available(lyrics)) {
        add_text(&content, -1, or_default(view->message, "No lyrics to display."));
    } else if (lyrics->synced.len) {
        for (size_t i = 0; i < lyrics->synced.len; ++i) add_text(&content, (int)i, tl_str_sv(&lyrics->synced.items[i].text));
    } else {
        for (size_t i = 0; i < lyrics->plain.len; ++i) add_text(&content, (int)i, tl_str_sv(&lyrics->plain.items[i]));
    }
    return content;
}

static tl_viewport draw_body(canvas *screen, const layout *area, const tl_view *view, const body *content, int row,
                             int available) {
    const int count = (int)content->rows.len;
    const int maximum = max_int(0, count - available);
    const int active = tl_view_active_line(view);
    const bool follows = !view->overview && view->lyrics->synced.len;
    int start = view->scroll;
    if (start < 0) {
        int focus = 0;
        while (focus < count && content->owners[focus] != active) ++focus;
        if (focus == count) focus = 0;
        start = follows ? focus - available / 3 : 0; /* Keep some earlier lyrics visible. */
    }
    start = clamp_int(start, 0, maximum);
    for (int i = 0; i < available && start + i < count; ++i) {
        const tl_sv text = tl_str_sv(&content->rows.items[start + i]);
        if (follows && active >= 0 && content->owners[start + i] == active && text.len) {
            tl_str padded = {0};
            tl_str_push(&padded, ' ');
            tl_str_append(&padded, text);
            tl_str_push(&padded, ' ');
            put(screen, row + i, area->left - 1, tl_str_sv(&padded), STYLE_CURRENT, true);
            tl_str_free(&padded);
        } else {
            put(screen, row + i, area->left, text, STYLE_TEXT, false);
        }
    }
    return (tl_viewport){start, maximum};
}

/* Describes the lyrics, the timing offset, or the visible rows. */
static tl_str describe_mode(const tl_view *view, int start, int available, int count) {
    const tl_lyrics *lyrics = view->lyrics;
    tl_str mode = {0};
    if (view->scroll >= 0) {
        tl_str_appendf(&mode, "%d\u2013%d / %d", start + 1, min_int(start + available, count), count);
    } else if (lyrics->synced.len && !isfinite(view->position)) {
        tl_str_append_c(&mode, "Playback time unavailable");
    } else if (lyrics->synced.len && view->offset != 0) {
        char label[96];
        if (snprintf(label, sizeof label, "Lyrics %+.2fs", view->offset) >= 0) tl_str_append_c(&mode, label);
    } else {
        tl_str_append_c(&mode, lyrics->synced.len ? "Synced lyrics" : lyrics->plain.len ? "Plain lyrics" : "Waiting for lyrics");
    }
    return mode;
}

static void draw_status(canvas *screen, const layout *area, const tl_view *view, int row, tl_sv mode) {
    tl_str playback = {0};
    tl_str_append(&playback, or_default(view->status, "Stopped"));
    tl_str_append_c(&playback, "  \u00b7  ");
    append_time(&playback, view->position);
    tl_str_append_c(&playback, "  \u00b7  ");
    tl_str_append(&playback, or_default(tl_str_sv(&view->track->player), "MPRIS"));
    tl_str clipped = tl_clip_text(view->notice.len ? view->notice : tl_str_sv(&playback), area->width, true);
    put(screen, row, area->left, tl_str_sv(&clipped), STYLE_MUTED, false);
    const int mode_width = tl_display_width(mode);
    if (!view->notice.len && tl_display_width(tl_str_sv(&playback)) + mode_width + 4 <= area->width)
        put(screen, row, area->left + area->width - mode_width, mode, STYLE_MUTED, false);
    tl_str_free(&clipped);
    tl_str_free(&playback);
}

static void draw_help(canvas *screen, const layout *area) {
    static const char *const choices[] = {
        "Space pause  n/b tracks  \u2191\u2193 scroll  Tab view  f follow  [/] sync  q quit",
        "Space pause  \u2191\u2193 scroll  Tab view  q quit",
        "Space pause  Tab  q quit",
    };
    int choice = 0;
    while (choice < 2 && tl_display_width(tl_sv_c(choices[choice])) > area->width) ++choice;
    put(screen, screen->height - 1, area->left, tl_sv_c(choices[choice]), STYLE_MUTED, false);
}

int tl_view_active_line(const tl_view *view) {
    if (!view->lyrics->synced.len || !isfinite(view->position)) return -1;
    return tl_active_line(&view->lyrics->synced, view->position + view->offset);
}

bool tl_view_draw(const tl_view *view, const tl_terminal *terminal, tl_viewport *viewport) {
    canvas screen = {.terminal = terminal};
    tl_terminal_size(&screen.height, &screen.width);
    append_style(&screen, STYLE_TEXT);
    tl_str_append_c(&screen.output, "\x1b[2J\x1b[H");
    *viewport = (tl_viewport){0};
    if (screen.height < 8 || screen.width < 30) {
        put(&screen, 0, 0, tl_sv_c("Please make the terminal larger (at least 30x8)."), STYLE_TEXT, false);
        return finish(&screen);
    }

    /* Larger terminals get more space between the parts. */
    const bool roomy = screen.height >= 24, tall_tabs = screen.height >= 26;
    layout area = {.width = min_int(100, screen.width - (screen.width >= 70 ? 8 : 4)), .compact = screen.height < 18};
    area.left = (screen.width - area.width) / 2;

    int row = area.compact ? 0 : 1;
    row += draw_title(&screen, &area, row, tl_str_sv(&view->track->title)) + (roomy ? 1 : 0);
    draw_artist(&screen, &area, row, tl_str_sv(&view->track->artist));
    row += area.compact ? 1 : 2;
    draw_tabs(&screen, &area, row, tall_tabs, view->overview);
    row += (tall_tabs ? 3 : 1) + (area.compact ? 0 : 1);
    tl_str rule = {0};
    append_rule(&rule, area.width);
    put(&screen, row, area.left, tl_str_sv(&rule), STYLE_RULE, false);
    tl_str_free(&rule);
    row += roomy ? 2 : 1;

    const int status_row = screen.height - (screen.height >= 14 ? 3 : 2);
    const int available = max_int(1, status_row - row - (area.compact ? 0 : 1));
    body content = read_body(view, area.width);
    *viewport = draw_body(&screen, &area, view, &content, row, available);
    tl_str mode = describe_mode(view, viewport->start, available, (int)content.rows.len);
    draw_status(&screen, &area, view, status_row, tl_str_sv(&mode));
    draw_help(&screen, &area);
    tl_str_free(&mode);
    tl_strs_free(&content.rows);
    free(content.owners);
    return finish(&screen);
}
