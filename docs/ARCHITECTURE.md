# Architecture

## Repository Layout

```text
terlg/
├── VERSION                      # Single source of truth for semantic version
├── CMakeLists.txt               # CMake 3.16+ build, CTest, and install definitions
├── Makefile                     # Make build, test, install, uninstall, and dist targets
├── install.sh                   # Self-contained universal Linux installer (curl/wget pipe-safe)
├── build.sh / run.sh / test.sh  # Quick-start wrapper scripts
├── src/                         # C17 application; each header sits beside its source
│   ├── main.c                   # Entry point, --help, --version, --check
│   ├── app.c                    # Main loop: keys, player polling, lyrics, redrawing
│   ├── config/                  # Command-line options
│   ├── player/                  # Tracks, D-Bus/MPRIS client, playback clock
│   ├── lyrics/                  # Search, HTTP, JSON, LRC, ranking, background loader
│   ├── ui/                      # Terminal control, text layout, drawing
│   └── util/                    # Strings, Unicode text, processes, cancellation, time
├── tests/                       # C unit and terminal tests, CLI tests, installer tests
├── scripts/                     # Build, dependency check, install, update, uninstall helpers
├── shell/completions/           # Bash and Fish tab-completion scripts
├── packaging/                   # DEB (Ubuntu/Debian), RPM (Fedora/openSUSE), PKGBUILD (Arch)
├── .github/workflows/           # CI and automated multi-architecture Release workflows
└── docs/                        # Installation, uninstallation, development, architecture, contributing
```

## How It Works

TERLG links to the C library and `libdbus-1`, and runs `curl` to download lyrics.

```text
music player ──D-Bus──> player/mpris ──> playback clock ──┐
                             │                            ├──> ui/view ──> terminal
                             └─ new track ─> lyrics/loader ┘
                                             (thread) └─ curl ─> LRCLIB
```

The main thread reads keys, polls the player, and draws. One background thread
loads lyrics, so a slow network never blocks the interface.

| Module | Responsibility |
| --- | --- |
| `app` | Holds the application state. Redraws only when something visible changed. |
| `config/config` | Parses and validates the command line. |
| `player/track` | Describes a song, and builds the keys that identify it. |
| `player/mpris` | Finds players, reads their state, and sends playback commands over D-Bus. |
| `player/playback_clock` | Estimates the position between polls and follows seeks. |
| `lyrics/search` | Turns track or video titles into search queries. |
| `lyrics/http` | Runs `curl` and reads its status and output. |
| `lyrics/json` | Parses JSON strictly, with limits on size, depth, and node count. |
| `lyrics/lrc` | Parses LRC timestamps and finds the active line. |
| `lyrics/lyrics` | Queries LRCLIB with retries, then ranks the results. |
| `lyrics/loader` | Runs searches on a thread, cancels outdated ones, and caches 64 results. |
| `ui/terminal` | Raw mode, the alternate screen, signals, and keys. Always restores the terminal. |
| `ui/text_layout` | Measures, clips, and wraps Unicode text, and removes control characters. |
| `ui/view` | Draws the Overview and Lyrics views. |
| `util/str` | Length-aware strings and lists. |
| `util/text` | Unicode trimming, lowercase and folding, line splitting, number parsing. |
| `util/process` | Runs programs without a shell, with output limits, timeouts, and cancellation. |
| `util/cancel` | A reference-counted, thread-safe cancellation flag. |

## Conventions

- **Names:** public functions and types start with `tl_`. Everything else is `static`.
- **Strings:** `tl_sv` borrows text; `tl_str` owns it. Lengths are explicit, because remote text may contain NUL bytes.
- **Ownership:** a zeroed struct is empty and valid unless its header says otherwise. Every owning type has a matching `_free` function.
- **Errors:** functions return `false` and fill in an error message. Running out of memory aborts the program.
- **Global state:** only the two signal flags, plus locale handles that are created once.
- **Untrusted text:** everything drawn passes through `ui/text_layout`, so metadata and lyrics cannot control the terminal.

## Design Decisions

- **No ncurses.** Each frame is written directly as ANSI sequences. This needs no extra library, and CAVA also uses direct output by default.
- **D-Bus instead of `playerctl`.** One library call replaces starting a program for every poll. Players are selected as `playerctl` selects them, but only on the session bus.
- **`curl` as a program.** It handles proxies and certificates as the system is configured, and keeps TLS out of this program.

## Universal Installer & Release Pipeline Architecture

1. **Single self-contained `install.sh`**: Wrapped in `main() { ... }; main "$@"` so truncated pipe downloads (`curl | bash`) cannot execute partially. `scripts/install.sh`, `scripts/update.sh`, and `scripts/uninstall.sh` reuse its verified core logic.
2. **Integrity & safety guarantees**:
   - Strict HTTPS (`--proto '=https' --tlsv1.2` / `--https-only`) for remote downloads.
   - Mandatory `SHA256SUMS` validation before extraction or execution.
   - Pre-extraction `tar -tzf` inspection rejecting absolute paths and `..` path traversal entries.
   - Atomic binary replacement with automatic backup and rollback if post-install `--version` fails.
   - Manifest-tracked uninstallation (`<prefix>/share/terlg/install-manifest.txt`) that validates path ownership and never modifies user configuration.
3. **Portable binary release builds**:
   - Compiled inside Ubuntu 22.04 (`glibc 2.35` baseline) containers on native `x86_64` and `aarch64` runners.
   - Linked dynamically only to the C library and `libdbus-1.so.3`, whose interfaces are stable across distributions.
   - Only packaged and published after all unit, CLI, and PTY integration tests pass on the target architecture.
