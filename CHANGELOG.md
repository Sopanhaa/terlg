# Changelog

All notable changes to TERLG (Terminal Lyrics) are documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Changed
- Rewrote the application in C17. It no longer uses or needs C++, and its options, keys, display, and lyrics selection are unchanged.
- Players are now contacted directly over D-Bus. `libdbus-1` replaces `playerctl` as a dependency, and building needs `pkg-config` and the D-Bus development files. Only the session bus is searched.
- `--check` reports the running players and `curl`, and no longer looks for `playerctl`.
- Shell completions list players with `dbus-send`.
- `scripts/build.sh --static-libstdcxx` is accepted but has no effect. The `TERLG_STATIC_LIBSTDCXX` CMake option and `STATIC_LIBSTDCXX` Make variable are gone.

### Added
- `TERLG_SANITIZE` CMake option, and CI jobs that run the tests with sanitizers.
- Single-source-of-truth `VERSION` file (`1.0.0`) shared across Make, CMake, the binary, packaging scripts, and release workflows.
- CLI flags `-V`/`--version` and `--check` for version reporting and runtime dependency/environment diagnostics.
- Universal Linux installer (`install.sh` and `scripts/install.sh`) supporting `curl`, `wget`, and Git workflows, Linux distribution and CPU architecture detection, strict SHA-256 checksum verification, archive path-traversal validation, atomic installation with rollback, PATH guidance, and `--from-source` fallback.
- Installation management scripts: `scripts/uninstall.sh`, `scripts/update.sh`, `scripts/build.sh`, and `scripts/check-dependencies.sh`.
- Modern `CMakeLists.txt` build configuration alongside enhanced `Makefile` (`install`, `uninstall`, `dist`, reproducible build flags).
- Shell completions for Bash (`shell/completions/terlg.bash`) and Fish (`shell/completions/terlg.fish`) with dynamic `playerctl` player completion.
- Linux distribution packaging configurations and build scripts for Debian/Ubuntu/Kubuntu (`.deb`), Fedora/openSUSE (`.spec`/`.rpm`), and Arch/EndeavourOS/Manjaro (`PKGBUILD`).
- GitHub Actions CI workflow (`.github/workflows/ci.yml`) and automated multi-architecture release workflow (`.github/workflows/release.yml`).
- Comprehensive installer and packaging test suite (`tests/test_installer.sh`) and expanded CLI tests (`tests/test_cli.sh`).
- Project documentation under `docs/` (`INSTALLATION.md`, `UNINSTALLATION.md`, `DEVELOPMENT.md`, `ARCHITECTURE.md`, `CONTRIBUTING.md`) and `.gitattributes` enforcing Unix LF line endings.

### Fixed
- Normalized Windows CRLF (`\r\n`) line endings to Unix LF across all shell scripts, Makefiles, headers, and C++ sources so `./build.sh`, `./run.sh`, and `./test.sh` execute cleanly on Linux.
- Added explicit `#include <csignal>` to `src/process.cpp` and explicit `_GNU_SOURCE` definitions for cross-compiler portability.
- Enabled passing an explicit binary path to `tests/test_terminal.cpp` for out-of-source CMake/CTest runs while preserving default `build/terminal-lyrics` compatibility.
