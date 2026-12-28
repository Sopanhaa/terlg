#ifndef TL_UI_TERMINAL_H
#define TL_UI_TERMINAL_H

#include "util/str.h"

#include <signal.h>
#include <termios.h>

#define TL_SIGNAL_COUNT 5

/* Handles interruption and resizing while the interface is open. */
typedef struct {
    struct sigaction previous[TL_SIGNAL_COUNT];
    int installed;
} tl_signals;

bool tl_signals_install(tl_signals *signals);
void tl_signals_restore(tl_signals *signals);
/* The signal that asked the program to stop, or 0. */
int tl_stop_signal(void);
/* Whether the terminal was resized since the last call. */
bool tl_take_resize(void);

/* The terminal in raw mode, showing the alternate screen. */
typedef struct {
    struct termios original;
    bool open;
    bool color;
    bool colors256;
} tl_terminal;

/* On failure returns false with *error set to a static message, and leaves the
 * terminal as it was. */
bool tl_terminal_open(tl_terminal *terminal, const char **error);
/* Safe to call more than once. */
void tl_terminal_close(tl_terminal *terminal);
void tl_terminal_size(int *rows, int *columns);
bool tl_terminal_write(tl_sv text);

/* Printable keys are their character codes; these are the others. */
enum {
    TL_KEY_NONE = -1,
    TL_KEY_INTERRUPT = 3,
    TL_KEY_ESCAPE = 27,
    TL_KEY_UP = 1000,
    TL_KEY_DOWN,
    TL_KEY_LEFT,
    TL_KEY_RIGHT,
    TL_KEY_PAGE_UP,
    TL_KEY_PAGE_DOWN,
    TL_KEY_HOME,
    TL_KEY_END,
    TL_KEY_BACK_TAB
};

/* Input that was read but not yet interpreted. A zeroed keyboard is ready. */
typedef struct {
    char pending[256];
    size_t len;
} tl_keyboard;

/* Waits up to timeout_ms for a key, or gives TL_KEY_NONE. Returns false with
 * *error set to a static message when the terminal cannot be read. */
bool tl_keyboard_next(tl_keyboard *keyboard, int timeout_ms, int *key, const char **error);

#endif
