# Development Guide

## Build Requirements

- Linux environment
- C++17 compiler (`g++` or `clang++`)
- `make` and/or `cmake` (>= 3.16)
- `bash` and `sh` for test and automation scripts
- Optional: `fish`, `shellcheck`, `dpkg-deb`, `rpmbuild`, `makepkg`

Verify your local toolchain:

```bash
./scripts/check-dependencies.sh --all
```

## Building

### Quick local build & run (legacy workflow preserved)

```bash
./build.sh
./run.sh
```

Both `build/terlg` (primary binary) and `build/terminal-lyrics` (compatibility symlink) are produced.

### Using Make

```bash
make                          # Default debug+optimized build (-O2 -g)
make CXXFLAGS="-O0 -g"        # Debug build
make STATIC_LIBSTDCXX=1 REPRODUCIBLE=1 STRIP_BINARY=1  # Portable release binary
make dist                     # Build dist/terlg-linux-<arch>.tar.gz + dist/SHA256SUMS
make clean                    # Remove build/ and dist/
```

### Using CMake

```bash
cmake -S . -B build/cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build/cmake --parallel
ctest --test-dir build/cmake --output-on-failure
```

### Using `scripts/build.sh`

```bash
./scripts/build.sh --make --test
./scripts/build.sh --cmake --release --test
./scripts/build.sh --cmake --release --static-libstdcxx --reproducible --strip --dist
```

## Running Tests

### Application unit, subprocess, CLI, and PTY integration tests

```bash
./test.sh
# or with CMake:
ctest --test-dir build/cmake --output-on-failure
```

All C++ and CLI tests run completely offline using mock `playerctl`/`curl` executables and a real POSIX pseudo-terminal (`posix_openpt`).

### Installer, updater, uninstaller, completion, and packaging tests

```bash
./tests/test_installer.sh
```

This tests fresh installation, piped `curl`/`wget` execution, `SHA-256` checksum verification and mismatch rejection, missing `SHA256SUMS`, path-traversal and corrupted archive rejection, updates, automatic rollback on broken binaries, dry-run and manifest-backed uninstallation, missing dependencies, unsupported architectures, Bash/Fish completions, packaging scripts, and source-build fallback.

## Versioning & Releasing

TERLG uses a single source of truth for its version: the root `VERSION` file.

To cut a new release (for example `v1.1.0`):

1. Update `VERSION` to `1.1.0`.
2. Update `CHANGELOG.md` with release notes under `[1.1.0]`.
3. Run `./test.sh` and `./tests/test_installer.sh`.
4. Commit the changes, push to `main`, and push the matching Git tag:
   ```bash
   git tag -a v1.1.0 -m "Release v1.1.0"
   git push origin v1.1.0
   ```
5. GitHub Actions (`.github/workflows/release.yml`) validates that the tag matches `VERSION`, builds and runs the full test suite on `x86_64` and `aarch64` (Ubuntu 22.04 glibc baseline with static `libstdc++`), packages `.tar.gz` and `.deb` artifacts, generates `SHA256SUMS`, smoke-tests `install.sh`, and publishes the GitHub Release.
