# TERLG — Terminal Lyrics

A lightweight Linux terminal app that shows synchronized lyrics for the music
playing in an MPRIS-compatible player.

![Terminal Lyrics interface](ui.jpg)

## Quick start

On Debian or Ubuntu:

```bash
sudo apt update
sudo apt install git build-essential curl playerctl
git clone https://github.com/Sopanhaa/terlg.git
cd terlg
./run.sh
```

Start a song in your music player, then run `./run.sh`. It builds TERLG and
starts it in the current terminal.

## Requirements

- Linux with an ANSI-capable terminal
- A C++17 compiler and `make`
- `curl`
- `playerctl`
- A running MPRIS-compatible music player

## Build and run

If you already have the dependencies:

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
playerctl --list-all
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

The tests use mocks and do not require internet access or a music player.

## Troubleshooting

If no player is found, make sure your music player is running and supports
MPRIS. Run `playerctl --list-all` in the same desktop session as TERLG.

If `playerctl` or `curl` is missing, install it with your distribution's
package manager, then run TERLG again.

## License

MIT — see [LICENSE](LICENSE).
