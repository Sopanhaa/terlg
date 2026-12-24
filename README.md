# Terminal Lyrics

A small Linux terminal app that shows synchronized lyrics for the music playing
in an MPRIS-compatible player.

![Terminal Lyrics interface](ui.jpg)

## Quick start

On Debian or Ubuntu:

```bash
sudo apt install git build-essential curl playerctl
git clone https://github.com/Sopanhaa/terlg.git
cd terlg
./run.sh
```

Start a song in your music player, then run `./run.sh`. The script builds the
app automatically.

If you already have the dependencies:

```bash
./run.sh
```

## Requirements

- Linux terminal with ANSI support
- C++17 compiler and `make`
- `curl`
- `playerctl`
- A running MPRIS-compatible music player

## Build and run manually

```bash
./build.sh
./build/terminal-lyrics
```

To choose a specific player:

```bash
playerctl --list-all
./run.sh --player PLAYER_NAME
```

## Controls

| Key | Action |
| --- | --- |
| Space | Play/pause |
| `n` / `b` | Next/previous track |
| Tab / Shift+Tab | Switch view |
| Up / Down | Scroll lyrics |
| `f` | Follow the current lyric |
| `[` / `]` | Delay/advance lyrics |
| `0` | Reset timing |
| `q` / Ctrl+C | Quit |

## Test

```bash
./test.sh
```

The tests use mocks and do not need internet access or a music player.
