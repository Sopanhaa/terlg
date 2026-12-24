# Architecture

## Repository Layout

```text
terlg/
├── VERSION                      # Single source of truth for semantic version
├── CMakeLists.txt               # CMake 3.16+ build, CTest, and install definitions
├── Makefile                     # Make build, test, install, uninstall, and dist targets
├── install.sh                   # Self-contained universal Linux installer (curl/wget pipe-safe)
├── build.sh / run.sh / test.sh  # Preserved quick-start wrapper scripts
├── include/terminal_lyrics/     # Public C++17 module headers
├── src/                         # C++17 application implementation
├── tests/                       # C++ unit/PTY tests, CLI tests, and installer test suite
├── scripts/                     # Build, dependency check, install, update, uninstall helpers
├── shell/completions/           # Bash and Fish tab-completion scripts
├── packaging/                   # DEB (Ubuntu/Debian), RPM (Fedora/openSUSE), PKGBUILD (Arch)
├── .github/workflows/           # CI and automated multi-architecture Release workflows
└── docs/                        # Installation, uninstallation, development, architecture, contributing
```

## Core C++17 Application Architecture

TERLG avoids external C++ dependencies entirely, relying only on the C++17 standard library and Linux/POSIX APIs.

| Module | Files | Responsibility |
| --- | --- | --- |
| Version | `include/terminal_lyrics/version.hpp` | Compile-time `app_name` and `app_version` injected from `VERSION`. |
| Models | `models.hpp`, `src/models.cpp` | `Track`, `LyricsResult`, cancellation token, monotonic clock, Unicode-aware `trim()` and `lowercase()`. |
| Process Runner | `process.hpp`, `src/process.cpp` | Safe non-shell subprocess execution (`posix_spawnp`), isolated process groups, stdout/stderr size caps, timeout/cancellation with `SIGKILL`, `find_command()`/`command_exists()`. |
| Player Interface | `player.hpp`, `src/player.cpp` | Queries MPRIS metadata and sends playback commands via `playerctl`. |
| Playback Clock | `playback_clock.hpp`, `src/playback_clock.cpp` | Smoothly interpolates track playback position between polls, detects seeks, and clamps to duration. |
| Lyrics Service | `lyrics_service.hpp`, `src/lyrics_service.cpp` | Self-contained bounded JSON parser, LRC parser, video/cover title normalization, LRCLIB HTTP queries via `curl`, duration-aware ranking, retry/backoff with cooperative cancellation. |
| Lyrics Loader | `lyrics_loader.hpp`, `src/lyrics_loader.cpp` | Background worker thread with request coalescing, superseded-request cancellation, and a 64-entry LRU cache. |
| Terminal UI | `ui.hpp`, `src/ui.cpp` | Alternate-screen ANSI renderer, raw terminal RAII management, signal handling (`SIGINT`/`SIGTERM`/`SIGHUP`/`SIGQUIT`/`SIGWINCH`), Unicode width & escape sanitization, Overview/Lyrics views. |
| CLI Entrypoint | `src/main.cpp` | Parses `--player`, `--refresh`, `--offset`, `--check`, `-V`/`--version`, `-h`/`--help`; validates dependencies and TTY; launches `tl::live()`. |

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
   - Linked with `-static-libstdc++ -static-libgcc` so binaries do not break across newer/older `libstdc++` versions.
   - Only packaged and published after all unit, CLI, and PTY integration tests pass on the target architecture.
