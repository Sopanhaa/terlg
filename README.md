# TERLG — Terminal Lyrics

A lightweight, dependency-minimal Linux terminal application written in C++17 that controls MPRIS-compatible music players and displays synchronized lyrics from [LRCLIB](https://lrclib.net/). No UI framework or heavy runtime is required.

![Terminal Lyrics interface](ui.jpg)

## Features

- **MPRIS playback control**: Play/pause and next/previous track controls via `playerctl` (Spotify, VLC, Firefox, Brave, and other MPRIS players).
- **Synchronized & plain lyrics**: Real-time lyric highlighting with automatic follow mode, manual scrolling, and live timing offset adjustment.
- **Smart lyrics resolution**: Cleans noisy video/cover titles, ranks matches by duration compatibility, and falls back to plain lyrics when timing would be inaccurate.
- **Responsive terminal UI**: Overview and Lyrics views, Unicode/CJK/emoji width handling, ANSI escape sanitization, 256-color / 16-color / `NO_COLOR` support, live resize handling, and guaranteed terminal restoration on exit or signals.
- **Lightweight & resilient**: Background lyric fetching with cancellation on rapid track switches, 64-track in-memory LRU cache, bounded process timeouts, and bounded JSON parsing.
- **CLI diagnostics & completions**: Built-in `--version`, `--help`, and `--check` commands plus Bash and Fish shell completions with dynamic player name discovery.
- **Universal Linux installer**: Checksum-verified (`SHA-256`) precompiled release installation, safe manifest-tracked uninstallation, atomic updates with rollback, and source-build fallback.

## Supported Linux Distributions

TERLG targets standard Linux systems with `glibc`, ANSI terminal support, `playerctl`, and `curl`.

| Distribution | Packaging / Method | Status |
| --- | --- | --- |
| Ubuntu / Kubuntu | Precompiled binary + Bash installer, DEB (`packaging/debian/`) | Installer, completions, and DEB packaging verified on Kubuntu/Ubuntu 26.04 (`x86_64`); C++ CI matrix configured for Ubuntu 22.04/24.04 (`x86_64`, `aarch64`) |
| Debian | Precompiled binary + Bash installer, DEB (`packaging/debian/`) | Packaging & CI workflow prepared (`debian:bookworm`); pending verification on Debian |
| Fedora | Precompiled binary + Bash installer, RPM (`packaging/fedora/`) | Packaging & CI workflow prepared (`fedora:41`); pending verification on Fedora |
| openSUSE | Precompiled binary + Bash installer, RPM (`packaging/fedora/`) | Packaging & CI workflow prepared (`opensuse/tumbleweed`); pending verification on openSUSE |
| Arch Linux / EndeavourOS / Manjaro | Precompiled binary + Bash installer, PKGBUILD (`packaging/arch/`) | Packaging & CI workflow prepared (`archlinux:latest`); pending verification on Arch-based distros |
| Other Linux (`x86_64`, `aarch64`, or source build) | Precompiled binary + Bash installer or `--from-source` | Universal installer & documented `--from-source` fallback prepared; pending target-platform testing |

> **Note on distribution testing:** Distribution support is reported conservatively. Only environments where TERLG has been directly built and tested are marked as tested; additional distributions have packaging scripts and GitHub Actions container jobs configured for verification.

## Requirements

### Runtime requirements

- Linux with an ANSI-capable terminal (at least 30 columns by 8 rows)
- [`playerctl`](https://github.com/altdesktop/playerctl) and an active MPRIS-compatible media player on the same D-Bus session
- `curl` (used to query LRCLIB)
- `tar` and `sha256sum` (or `shasum`) for the universal installer

Install runtime dependencies for your distribution:

```bash
# Ubuntu / Kubuntu / Debian
sudo apt-get update && sudo apt-get install -y playerctl curl

# Fedora
sudo dnf install -y playerctl curl

# Arch Linux / EndeavourOS / Manjaro
sudo pacman -S --needed playerctl curl

# openSUSE
sudo zypper install -y playerctl curl
```

### Build requirements (only if building from source)

- C++17 compiler (`g++` or `clang++`)
- `make` or `cmake` (>= 3.16)
- `git` (optional, for cloning)

Check your system dependencies automatically:

```bash
./scripts/check-dependencies.sh --all
```

## One-Command Installation

Install TERLG to `~/.local/bin` (no `root` required) with automatic platform detection and SHA-256 verification:

```bash
curl -fsSL https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash
```

If no precompiled release is published yet for your architecture, add `--from-source` (see [Git installation](#git-installation) or [docs/INSTALLATION.md](docs/INSTALLATION.md)).

## curl Installation

Install latest stable release to `~/.local/bin`:

```bash
curl -fsSL https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash
```

Install a specific version:

```bash
curl -fsSL https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash -s -- --version v1.0.0
```

Install system-wide to `/usr/local/bin` (explicitly requests `sudo` only when needed):

```bash
curl -fsSL https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash -s -- --system
```

## wget Installation

Install latest stable release to `~/.local/bin`:

```bash
wget -qO- https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash
```

Install a specific version:

```bash
wget -qO- https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash -s -- --version v1.0.0
```

## Git Installation

```bash
git clone https://github.com/Sopanhaa/terlg.git
cd terlg
./scripts/install.sh
```

To build directly from the cloned source instead of downloading a release binary:

```bash
./scripts/install.sh --from-source
```

You can also run TERLG directly from the repository without installing it:

```bash
./run.sh
```

## Manual Installation

### Build and install with Make

```bash
make
make install PREFIX="$HOME/.local"
```

### Build and install with CMake

```bash
cmake -S . -B build/cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build/cmake --parallel
cmake --install build/cmake --prefix "$HOME/.local"
```

Or use the build helper script:

```bash
./scripts/build.sh --cmake --release --test
```

### Native distribution packages

See [docs/INSTALLATION.md](docs/INSTALLATION.md) for building and installing `.deb` (`packaging/debian/build-deb.sh`), `.rpm` (`packaging/fedora/build-rpm.sh`), and Arch `PKGBUILD` (`packaging/arch/build-pkgbuild.sh`) packages.

## Usage

Start a song in your music player, then run:

```bash
terlg
```

### Command-line options

```text
Usage: terlg [OPTIONS]
```

| Option | Description |
| --- | --- |
| `--player NAME` | Choose an MPRIS player reported by `playerctl --list-all` (e.g. `spotify`, `vlc`, `brave`). |
| `--refresh SECONDS` | Playback polling interval (default `0.5`, minimum `0.1`). |
| `--offset SECONDS` | Initial lyric timing offset; positive values advance lyrics (default `0`). |
| `--check` | Check TERLG version, executable path, runtime dependencies, MPRIS players, and terminal environment. |
| `-V`, `--version` | Display installed TERLG version. |
| `-h`, `--help` | Display command-line usage instructions. |

Both `--player NAME` and `--player=NAME` forms are supported.

### Keyboard controls

| Key | Action |
| --- | --- |
| `Space` | Play or pause |
| `n` / `b` | Next / previous track |
| `Tab`, `Shift+Tab`, `Left` / `Right` | Switch between Overview and Lyrics views |
| `1` / `2` | Jump directly to Overview / Lyrics |
| `Up` / `Down` | Scroll one line (pauses automatic following) |
| `Page Up` / `Page Down` | Scroll five lines |
| `Home` / `End` | Jump to top / bottom |
| `f` | Resume automatic lyric following |
| `[` or `-` | Delay lyrics by `0.25s` |
| `]` or `+` | Advance lyrics by `0.25s` |
| `0` | Reset lyric timing offset |
| `q` or `Ctrl+C` | Quit and restore terminal |

## Update Instructions

Check if an update is available:

```bash
./scripts/update.sh --check
```

Update to the latest stable release (with SHA-256 verification and automatic rollback on failure):

```bash
./scripts/update.sh
```

Or update without a local Git clone:

```bash
curl -fsSL https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash -s -- --update
```

Force reinstall the current version:

```bash
./scripts/update.sh --reinstall
```

## Uninstallation

Safely remove TERLG-owned binaries, completions, and install manifest (user configuration and unrelated files are never touched):

```bash
./scripts/uninstall.sh
```

Or uninstall without a local Git clone:

```bash
curl -fsSL https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash -s -- --uninstall
```

For system-wide installations:

```bash
./scripts/uninstall.sh --system
```

Preview files that would be removed without deleting anything:

```bash
./scripts/uninstall.sh --dry-run
```

See [docs/UNINSTALLATION.md](docs/UNINSTALLATION.md) for package-manager removal instructions (`apt`, `dnf`, `pacman`, `zypper`).

## Troubleshooting

### `terlg: command not found` after installation

Ensure `~/.local/bin` is in your `PATH`:

- **Bash**:
  ```bash
  echo 'export PATH="$HOME/.local/bin:$PATH"' >> ~/.bashrc
  source ~/.bashrc
  ```
- **Fish**:
  ```fish
  fish_add_path "$HOME/.local/bin"
  ```
- **Zsh**:
  ```bash
  echo 'export PATH="$HOME/.local/bin:$PATH"' >> ~/.zshrc
  source ~/.zshrc
  ```

### Missing `playerctl` or `curl`

Run the built-in diagnostic check:

```bash
terlg --check
```

Install any missing runtime packages using the commands under [Requirements](#requirements).

### No active music player found

1. Ensure your music player is running and supports Linux MPRIS media controls.
2. Run `playerctl --list-all` inside the same desktop/D-Bus session.
3. If multiple players are listed, specify one explicitly with `terlg --player NAME`.
4. Verify `playerctl metadata` works independently.

### No precompiled binary for your CPU architecture

Precompiled release binaries are built for `x86_64` and `aarch64`. On other Linux architectures, build from source:

```bash
./scripts/install.sh --from-source
```

### Lyrics are missing or out of sync

- Check internet connectivity to `https://lrclib.net`.
- Use `[` (delay) or `]` (advance) in `0.25s` increments, or `0` to reset.
- If a track's duration differs significantly from the LRCLIB record, TERLG falls back to plain lyrics rather than displaying misleading timestamps.

### Terminal layout or color issues

- Resize the terminal to at least 30 columns by 8 rows.
- Set `NO_COLOR=1` to run in monochrome mode.
- If the process was forcibly terminated (`SIGKILL`) before restoring terminal state, run `reset`.

## Development and Contribution

Run the full automated test suite (offline, using mocks and a pseudo-terminal):

```bash
./test.sh
```

Run the installer and packaging test suite:

```bash
./tests/test_installer.sh
```

Read the full guides:

- [docs/INSTALLATION.md](docs/INSTALLATION.md) — Detailed installation, PATH setup, completions, and native packaging
- [docs/UNINSTALLATION.md](docs/UNINSTALLATION.md) — Safe removal across every installation method
- [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) — Building, testing, and releasing TERLG
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — C++ module structure and installer/release architecture
- [docs/CONTRIBUTING.md](docs/CONTRIBUTING.md) — Contribution workflow and coding standards
- [CHANGELOG.md](CHANGELOG.md) — Version history

## License

MIT License — see [LICENSE](LICENSE).
