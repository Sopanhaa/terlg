#include "ui/terminal.h"

#include <errno.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define ENTER_SCREEN "\x1b[?1049h\x1b[?25l"
#define LEAVE_SCREEN "\x1b[0m\x1b[?25h\x1b[?1049l"
#define ESCAPE '\x1b'

/* Signal handlers can only communicate through globals. */
static volatile sig_atomic_t stopping;
static volatile sig_atomic_t resized;

static const int handled_signals[TL_SIGNAL_COUNT] = {SIGINT, SIGTERM, SIGHUP, SIGQUIT, SIGWINCH};

static void handle_signal(int number) {
    if (number == SIGWINCH) resized = 1;
    else stopping = number;
}

bool tl_signals_install(tl_signals *signals) {
    *signals = (tl_signals){0};
    stopping = 0;
    resized = 0;
    struct sigaction action = {0};
    action.sa_handler = handle_signal;
    sigemptyset(&action.sa_mask);
    for (int i = 0; i < TL_SIGNAL_COUNT; ++i) {
        if (sigaction(handled_signals[i], &action, &signals->previous[i]) == -1) {
            tl_signals_restore(signals);
            return false;
        }
        ++signals->installed;
    }
    return true;
}

void tl_signals_restore(tl_signals *signals) {
    for (int i = 0; i < signals->installed; ++i) sigaction(handled_signals[i], &signals->previous[i], NULL);
    signals->installed = 0;
}

int tl_stop_signal(void) {
    return stopping;
}

bool tl_take_resize(void) {
    const bool changed = resized != 0;
    resized = 0;
    return changed;
}

bool tl_terminal_write(tl_sv text) {
    size_t done = 0;
    while (done < text.len) {
        const ssize_t count = write(STDOUT_FILENO, text.data + done, text.len - done);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        done += (size_t)count;
    }
    return true;
}

bool tl_terminal_open(tl_terminal *terminal, const char **error) {
    *terminal = (tl_terminal){0};
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
        *error = "Live view requires an interactive terminal.";
        return false;
    }
    if (tcgetattr(STDIN_FILENO, &terminal->original) == -1) {
        *error = "Cannot read terminal settings.";
        return false;
    }
    struct termios raw = terminal->original;
    raw.c_iflag &= ~(tcflag_t)(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
    raw.c_oflag &= ~(tcflag_t)OPOST;
    raw.c_cflag |= CS8;
    raw.c_lflag &= ~(tcflag_t)(ECHO | ICANON | IEXTEN);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) == -1) {
        *error = "Cannot set terminal input mode.";
        return false;
    }
    terminal->open = true;
    if (!tl_terminal_write(tl_sv_c(ENTER_SCREEN))) {
        tl_terminal_close(terminal);
        *error = "Cannot write to the terminal.";
        return false;
    }
    const char *term = getenv("TERM");
    terminal->color = !getenv("NO_COLOR") && term && strcmp(term, "dumb") != 0;
    terminal->colors256 = terminal->color && (strstr(term, "256color") || getenv("COLORTERM"));
    return true;
}

void tl_terminal_close(tl_terminal *terminal) {
    if (!terminal->open) return;
    /* Restore the input settings even if output has failed. */
    (void)tl_terminal_write(tl_sv_c(LEAVE_SCREEN));
    while (tcsetattr(STDIN_FILENO, TCSANOW, &terminal->original) == -1 && errno == EINTR) {}
    terminal->open = false;
}

void tl_terminal_size(int *rows, int *columns) {
    struct winsize size = {0};
    const bool known = ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) != -1 && size.ws_row && size.ws_col;
    *rows = known ? size.ws_row : 24;
    *columns = known ? size.ws_col : 80;
}

static bool read_input(tl_keyboard *keyboard, int timeout_ms, const char **error) {
    struct pollfd input = {STDIN_FILENO, POLLIN, 0};
    const int ready = poll(&input, 1, timeout_ms);
    if (ready < 0 && errno != EINTR) {
        *error = "Cannot poll terminal input.";
        return false;
    }
    if (ready <= 0) return true;
    if (input.revents & (POLLHUP | POLLERR | POLLNVAL)) {
        stopping = SIGHUP;
        return true;
    }
    if (!(input.revents & POLLIN) || keyboard->len == sizeof keyboard->pending) return true;
    const ssize_t count =
        read(STDIN_FILENO, keyboard->pending + keyboard->len, sizeof keyboard->pending - keyboard->len);
    if (count > 0) {
        keyboard->len += (size_t)count;
    } else if (count < 0 && errno != EINTR && errno != EAGAIN) {
        *error = "Cannot read terminal input.";
        return false;
    }
    return true;
}

static void consume(tl_keyboard *keyboard, size_t count) {
    keyboard->len -= count;
    memmove(keyboard->pending, keyboard->pending + count, keyboard->len);
}

/* The offset of the character that ends an escape sequence, or len. */
static size_t sequence_end(const tl_keyboard *keyboard) {
    size_t end = 2;
    while (end < keyboard->len && !(keyboard->pending[end] >= '@' && keyboard->pending[end] <= '~')) ++end;
    return end < keyboard->len ? end : keyboard->len;
}

/* Interprets a complete sequence such as ESC [ A or ESC [ 5 ; 2 ~. */
static int decode_sequence(tl_sv sequence) {
    switch (sequence.data[sequence.len - 1]) {
    case 'A': return TL_KEY_UP;
    case 'B': return TL_KEY_DOWN;
    case 'C': return TL_KEY_RIGHT;
    case 'D': return TL_KEY_LEFT;
    case 'H': return TL_KEY_HOME;
    case 'F': return TL_KEY_END;
    case 'Z': return TL_KEY_BACK_TAB;
    case '~': break;
    default: return TL_KEY_NONE;
    }
    tl_sv number = tl_sv_sub(sequence, 2, sequence.len - 3);
    number = tl_sv_sub(number, 0, tl_sv_find(number, ";", 0));
    if (number.len != 1) return TL_KEY_NONE;
    switch (number.data[0]) {
    case '1':
    case '7': return TL_KEY_HOME;
    case '4':
    case '8': return TL_KEY_END;
    case '5': return TL_KEY_PAGE_UP;
    case '6': return TL_KEY_PAGE_DOWN;
    default: return TL_KEY_NONE;
    }
}

bool tl_keyboard_next(tl_keyboard *keyboard, int timeout_ms, int *key, const char **error) {
    /* The rest of an escape sequence arrives almost immediately. */
    enum { SEQUENCE_TIMEOUT_MS = 15 };
    const char *pending = keyboard->pending;
    *key = TL_KEY_NONE;
    if (!keyboard->len && !read_input(keyboard, timeout_ms, error)) return false;
    if (!keyboard->len) return true;
    if (pending[0] != ESCAPE) {
        *key = (unsigned char)pending[0];
        consume(keyboard, 1);
        return true;
    }
    if (keyboard->len == 1 || ((pending[1] == '[' || pending[1] == 'O') && keyboard->len < 3)) {
        if (!read_input(keyboard, SEQUENCE_TIMEOUT_MS, error)) return false;
    }
    if (keyboard->len == 1 || (pending[1] != '[' && pending[1] != 'O')) {
        *key = TL_KEY_ESCAPE;
        consume(keyboard, 1);
        return true;
    }
    size_t end = sequence_end(keyboard);
    if (end == keyboard->len) {
        if (!read_input(keyboard, SEQUENCE_TIMEOUT_MS, error)) return false;
        end = sequence_end(keyboard);
    }
    if (end == keyboard->len) {
        keyboard->len = 0;
        return true;
    }
    *key = decode_sequence(tl_sv_n(pending, end + 1));
    consume(keyboard, end + 1);
    return true;
}
