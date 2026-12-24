# Uninstallation Guide

TERLG uninstalls cleanly and removes **only TERLG-owned files**. User configuration files and unrelated files in shared directories (`~/.local/bin`, `/usr/local/bin`) are never touched.

## 1. Universal Installer Uninstallation

### From a cloned repository

```bash
./scripts/uninstall.sh
```

### Without a cloned repository

```bash
curl -fsSL https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash -s -- --uninstall
```

Or with `wget`:

```bash
wget -qO- https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash -s -- --uninstall
```

### Preview before removing (`--dry-run`)

```bash
./scripts/uninstall.sh --dry-run
```

### System-wide or custom prefix installations

If TERLG was installed with `--system` (`/usr/local`):

```bash
./scripts/uninstall.sh --system
```

If TERLG was installed under a custom `--prefix`:

```bash
./scripts/uninstall.sh --prefix /path/to/prefix
```

## 2. How Safe Removal Works

1. When TERLG is installed via `install.sh`, an install manifest is recorded at `<prefix>/share/terlg/install-manifest.txt`.
2. During uninstallation, `uninstall.sh` validates every path in the manifest to ensure it is an absolute, traversal-free TERLG-owned path (`*/terlg`, `*/terlg.fish`, or `*/terlg/install-manifest.txt`) before deleting it.
3. If no manifest is present (for example after a manual `make install`), the uninstaller verifies the binary identifies itself as `terlg` before removing it.
4. Only the TERLG-owned state directory (`<prefix>/share/terlg`) is removed with `rmdir` if empty.

## 3. Manual Make Uninstallation

```bash
make uninstall PREFIX="$HOME/.local"
```

Or for system-wide Make installs:

```bash
sudo make uninstall PREFIX=/usr/local
```

## 4. Distribution Package Removal

**Ubuntu / Kubuntu / Debian (`.deb`):**
```bash
sudo apt remove terlg
```

**Fedora (`.rpm`):**
```bash
sudo dnf remove terlg
```

**openSUSE (`.rpm`):**
```bash
sudo zypper remove terlg
```

**Arch Linux / EndeavourOS / Manjaro (`PKGBUILD`):**
```bash
sudo pacman -R terlg
```
