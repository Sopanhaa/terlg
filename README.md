# TERLG — Terminal Lyrics

A lightweight C++17 Linux terminal app that controls MPRIS music players and displays synchronized lyrics from [LRCLIB](https://lrclib.net/).

![Terminal Lyrics interface](ui.jpg)

## Features

- Play, pause, next, and previous track controls via `playerctl` (Spotify, VLC, Firefox, Brave, etc.)
- Synchronized lyric highlighting with auto-follow, manual scrolling, and live timing offset
- Plain-text fallback when synchronized lyrics are unavailable or mismatched
- Clean ANSI terminal UI with Unicode/CJK support, resizing, and `NO_COLOR` mode
- Bash and Fish shell completions plus built-in `--check` diagnostics

## Requirements

Install runtime dependencies (`playerctl` and `curl`):

```bash
# Ubuntu / Kubuntu / Debian
sudo apt install playerctl curl

# Fedora
sudo dnf install playerctl curl

# Arch / EndeavourOS / Manjaro
sudo pacman -S --needed playerctl curl

# openSUSE
sudo zypper install playerctl curl
```

## Install

**curl** (installs to `~/.local/bin`, SHA-256 verified):

```bash
curl -fsSL https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash
```

**wget:**

```bash
wget -qO- https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash
```

**Git / build from source:**

```bash
git clone https://github.com/Sopanhaa/terlg.git
cd terlg
./scripts/install.sh --from-source
```

For system-wide installs (`--system`), specific versions (`--version`), manual Make/CMake builds, or DEB/RPM/Arch packages, see [docs/INSTALLATION.md](docs/INSTALLATION.md).

## Usage

Start a song in your music player, then run:

```bash
terlg
```

Common options:

```bash
terlg --player spotify   # Choose a specific player (see: playerctl --list-all)
terlg --refresh 0.5      # Polling interval in seconds (minimum 0.1)
terlg --offset 0.25      # Shift lyrics earlier (+) or later (-)
terlg --check            # Check dependencies and installation
terlg --version          # Show version
terlg --help             # Show all options
```

## Controls

| Key | Action |
| --- | --- |
| `Space` | Play / pause |
| `n` / `b` | Next / previous track |
| `Tab` / `Shift+Tab` | Switch Overview / Lyrics view |
| `Up` / `Down` | Scroll lyrics |
| `f` | Follow current lyric |
| `[` / `]` | Delay / advance lyrics (`0.25s`) |
| `0` | Reset timing offset |
| `q` / `Ctrl+C` | Quit |

## Update & Uninstall

```bash
# Update
curl -fsSL https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash -s -- --update

# Uninstall
curl -fsSL https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash -s -- --uninstall
```

If installed from a Git clone, you can also run `./scripts/update.sh` or `./scripts/uninstall.sh`. See [docs/UNINSTALLATION.md](docs/UNINSTALLATION.md) for package-manager removal.

## Documentation

- [Installation Guide](docs/INSTALLATION.md) — PATH setup, completions, Make/CMake, DEB/RPM/Arch packaging
- [Uninstallation Guide](docs/UNINSTALLATION.md) — Safe removal across all install methods
- [Development Guide](docs/DEVELOPMENT.md) — Building, testing (`./test.sh`), and releasing
- [Architecture](docs/ARCHITECTURE.md) — Codebase layout and installer design
- [Contributing](docs/CONTRIBUTING.md) — Contribution guidelines
- [Changelog](CHANGELOG.md) — Release history

## License

MIT — see [LICENSE](LICENSE).
