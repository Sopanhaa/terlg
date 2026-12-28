# TERLG — Terminal Lyrics

A lightweight Linux terminal app, written in C17, that shows synchronized lyrics for the music
playing in an MPRIS-compatible player.

![Terminal Lyrics interface](ui.jpg)

## Quick start

On Debian or Ubuntu:

```bash
sudo apt update
sudo apt install git build-essential pkg-config libdbus-1-dev curl
git clone https://github.com/Sopanhaa/terlg.git
cd terlg
./run.sh
```

Start a song in your music player, then run `./run.sh`. It builds TERLG and
starts it in the current terminal.

## Requirements

- Linux with an ANSI-capable terminal
- GCC or Clang, and `make`
- `pkg-config` and the D-Bus development files (`libdbus-1-dev`)
- `curl`
- A running MPRIS-compatible music player

## Build and run

For other distributions, this prints the packages you need:

```bash
./scripts/check-dependencies.sh --all
```

Then build and start TERLG:

```bash
./run.sh
```

To build without starting TERLG:

```bash
./build.sh
```

Then run the built app:

```bash
./build/terlg
```

To choose a specific player:

```bash
./build/terlg --check          # lists the running players
./run.sh --player PLAYER_NAME
```

## Controls

| Key | Action |
| --- | --- |
| `Space` | Play or pause |
| `n` / `b` | Next / previous track |
| `Tab` / `Shift+Tab` | Switch views |
| `Up` / `Down` | Scroll lyrics |
| `f` | Follow the current lyric |
| `[` / `]` | Delay / advance lyrics |
| `0` | Reset timing |
| `q` / `Ctrl+C` | Quit |

## Test

```bash
./test.sh
```

The tests use fake players and a fake `curl`, so they need neither internet
access nor a music player. The player tests are skipped if `dbus-daemon` is not
installed.

## Troubleshooting

Start with `./build/terlg --check`. It shows what is missing and which players
TERLG can see.

- **No players found:** start your music player, and make sure it supports
  MPRIS. Run TERLG in the same desktop session as the player.
- **Could not connect to the D-Bus session bus:** you are probably using `sudo`,
  SSH, or a container. Run TERLG as your normal user on the desktop.
- **The wrong player is shown:** choose one with `--player`. You can list
  several in order of preference: `--player spotify,vlc`.
- **`curl` is missing:** install it with your distribution's package manager.
- **Package `dbus-1` not found (while building):** install the D-Bus
  development files, such as `libdbus-1-dev`.
- **Lyrics are early or late:** press `[` to delay them or `]` to advance them.

## More documentation

- [Installation](docs/INSTALLATION.md) and [uninstallation](docs/UNINSTALLATION.md)
- [Architecture](docs/ARCHITECTURE.md)
- [Development guide](docs/DEVELOPMENT.md) and [contributing](docs/CONTRIBUTING.md)

## License

MIT — see [LICENSE](LICENSE).
