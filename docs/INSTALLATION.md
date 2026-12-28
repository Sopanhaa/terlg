# Installation Guide

This guide covers every supported method for installing **TERLG** (`terlg`) on Linux.

## 1. Prerequisites

TERLG requires the following on Linux:

- `libdbus-1` (to talk to MPRIS-compatible music players; already present on most desktops)
- `curl` (to fetch lyrics from LRCLIB)
- `tar` and `sha256sum` (or `shasum`) for the universal installer

### Install runtime dependencies by distribution

**Ubuntu / Kubuntu / Debian:**
```bash
sudo apt-get update && sudo apt-get install -y libdbus-1-3 curl
```

**Fedora:**
```bash
sudo dnf install -y dbus-libs curl
```

**Arch Linux / EndeavourOS / Manjaro:**
```bash
sudo pacman -S --needed dbus curl
```

**openSUSE:**
```bash
sudo zypper install -y libdbus-1-3 curl
```

## 2. Universal Installer (`curl` or `wget`)

The universal installer (`install.sh`):

1. Detects your Linux distribution, CPU architecture (`x86_64`, `aarch64`), and package manager.
2. Checks required runtime dependencies and reports exact package commands if anything is missing.
3. Downloads `terlg-linux-<arch>.tar.gz` and `SHA256SUMS` over HTTPS (TLS 1.2+).
4. Verifies the SHA-256 digest before extracting anything, and validates the archive contains no unsafe path traversals.
5. Installs `terlg` into `~/.local/bin` by default (no root privileges required), along with Bash and Fish completions and a manifest file at `~/.local/share/terlg/install-manifest.txt`.
6. Verifies the installed binary responds to `--version` and rolls back automatically if verification fails.

### Using `curl`

```bash
curl -fsSL https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash
```

### Using `wget`

```bash
wget -qO- https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash
```

### Common installer options

Pass options after `bash -s --`:

| Option | Effect |
| --- | --- |
| `--version v1.0.0` | Install a specific release version. |
| `--system` | Install system-wide to `/usr/local` (prompts for `sudo` only if destination requires root). |
| `--prefix DIR` | Install under a custom prefix (default: `~/.local`). |
| `--bin-dir DIR` | Override binary output directory (default: `<prefix>/bin`). |
| `--reinstall` | Reinstall even if the target version is already installed. |
| `--from-source` | Compile and install from source instead of downloading a precompiled binary. |
| `--allow-source-fallback` | Automatically compile from source if no compatible precompiled binary exists. |
| `--no-completions` | Skip installing Bash and Fish completion scripts. |
| `--strict-deps` | Abort if `libdbus-1` or `curl` is missing. |
| `--dry-run` | Print planned actions without modifying the filesystem. |

Examples:

```bash
# Install a specific release
curl -fsSL https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash -s -- --version v1.0.0

# Install system-wide
curl -fsSL https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash -s -- --system

# Dry run
curl -fsSL https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash -s -- --dry-run
```

## 3. Git Installation & Source-Build Fallback

Clone the repository and run `./scripts/install.sh`:

```bash
git clone https://github.com/Sopanhaa/terlg.git
cd terlg
./scripts/install.sh
```

### Source-build fallback (unsupported architecture or local development)

If no compatible precompiled binary exists for your CPU architecture (for example `armv7l` or `riscv64`), or if you prefer compiling locally:

1. Install build tools:
   ```bash
   # Check what is missing and view the exact command for your distro:
   ./scripts/check-dependencies.sh --all
   ```
2. Build and install from source:
   ```bash
   ./scripts/install.sh --from-source
   ```

## 4. Manual Build & Installation

You need GCC or Clang, `pkg-config`, the D-Bus development files, and `make` or CMake 3.16+:

```bash
# Ubuntu / Debian
sudo apt-get install -y build-essential pkg-config libdbus-1-dev cmake
# Fedora
sudo dnf install -y gcc pkgconf-pkg-config dbus-devel make cmake
# Arch Linux
sudo pacman -S --needed base-devel dbus cmake
# openSUSE
sudo zypper install -y gcc pkg-config dbus-1-devel make cmake
```

### Using Make

```bash
make
make install PREFIX="$HOME/.local"
```

System-wide:

```bash
sudo make install PREFIX=/usr/local
```

### Using CMake

```bash
cmake -S . -B build/cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build/cmake --parallel
ctest --test-dir build/cmake --output-on-failure
cmake --install build/cmake --prefix "$HOME/.local"
```

## 5. Distribution Native Packages

### Debian / Ubuntu / Kubuntu (`.deb`)

Build a `.deb` package from a compiled binary:

```bash
./scripts/build.sh --cmake --release --test
./packaging/debian/build-deb.sh --binary build/cmake/terlg
sudo apt install ./dist/terlg_*.deb
```

### Fedora / openSUSE (`.rpm`)

Requires `rpm-build`, `cmake`, `gcc`, `make`, and `dbus-devel` (openSUSE: `dbus-1-devel`):

```bash
./packaging/fedora/build-rpm.sh
# Fedora:
sudo dnf install ./dist/rpm/RPMS/*/terlg-*.rpm
# openSUSE:
sudo zypper install ./dist/rpm/RPMS/*/terlg-*.rpm
```

To inspect the rendered spec file without `rpmbuild`:

```bash
./packaging/fedora/build-rpm.sh --spec-only
```

### Arch Linux / EndeavourOS / Manjaro (`PKGBUILD`)

Requires `base-devel`, `dbus`, and `cmake`:

```bash
./packaging/arch/build-pkgbuild.sh --local --build
sudo pacman -U ./dist/arch/terlg-*.pkg.tar.*
```

## 6. Configuring `PATH` and Shell Completions

By default, TERLG installs to `~/.local/bin/terlg`. If `~/.local/bin` is not in your `PATH`:

- **Bash** (`~/.bashrc`):
  ```bash
  export PATH="$HOME/.local/bin:$PATH"
  ```
- **Fish**:
  ```fish
  fish_add_path "$HOME/.local/bin"
  ```
- **Zsh** (`~/.zshrc`):
  ```bash
  export PATH="$HOME/.local/bin:$PATH"
  ```

### Enabling shell completions manually

The installer automatically places completions in standard user or vendor directories:

- Bash: `~/.local/share/bash-completion/completions/terlg` (user) or `/usr/local/share/bash-completion/completions/terlg` (system)
- Fish: `~/.config/fish/completions/terlg.fish` (user) or `/usr/local/share/fish/vendor_completions.d/terlg.fish` (system)

If your Bash setup does not auto-load user completions, add this to `~/.bashrc`:

```bash
if [ -f "$HOME/.local/share/bash-completion/completions/terlg" ]; then
    source "$HOME/.local/share/bash-completion/completions/terlg"
fi
```

## 7. Verify Installation

```bash
terlg --version
terlg --check
```
