# Contributing to TERLG

Thank you for your interest in contributing to TERLG!

## Technology & Design Principles

- Keep the stack minimal: **C17**, **Bash**, **Fish** (completions), **CMake / Make**, **Markdown**, and **GitHub Actions**.
- Do not introduce unnecessary runtimes or heavy dependencies (no JavaScript, Node.js, Python, or UI frameworks).
- Preserve existing CLI options, keyboard shortcuts, and offline test coverage.
- Keep `VERSION` as the single source of truth — do not hardcode release versions in scripts, packaging templates, or C sources.
- Use Unix LF line endings (enforced by `.gitattributes`).

## Code Quality Guidelines

### C
- Follow the conventions in [ARCHITECTURE.md](ARCHITECTURE.md#conventions). Release everything a function acquires on every path.
- Compile without warnings with both `gcc` and `clang`, and pass the tests with the sanitizers in [DEVELOPMENT.md](DEVELOPMENT.md#sanitizers).
- Never execute subprocesses through a shell (`posix_spawnp` directly via `tl_run_process`).
- Sanitize all untrusted remote/player strings before writing to the terminal.

### Bash
- Use `#!/usr/bin/env bash`, `set -euo pipefail`, and `IFS=$'\n\t'`.
- Double-quote all variable expansions.
- Pass `shellcheck` cleanly with zero warnings.
- Never silently escalate privileges or execute unverified downloads.

## Submitting Changes

1. Fork the repository and create a feature branch from `main`.
2. Make focused, modular changes and add tests covering new behavior or bug fixes.
3. Run all test suites locally:
   ```bash
   ./test.sh
   ./tests/test_installer.sh
   ```
4. Update relevant documentation (`README.md`, `docs/`, `CHANGELOG.md`).
5. Open a pull request describing the motivation, architectural decisions, and test results.
