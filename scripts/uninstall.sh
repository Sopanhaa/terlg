#!/usr/bin/env bash
set -euo pipefail
IFS=$'\n\t'

SCRIPT_DIR="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -P -- "${SCRIPT_DIR}/.." && pwd)"
INSTALLER="${REPO_ROOT}/install.sh"

usage() {
    cat <<'EOF'
Usage: scripts/uninstall.sh [OPTIONS]

Safely remove TERLG-owned binaries, shell completions, and install manifest.
User configuration files and unrelated files are never touched.

Options:
  --system        Uninstall from system-wide prefix (/usr/local)
  --prefix DIR    Uninstall from custom prefix (default: ~/.local)
  --bin-dir DIR   Override binary directory (default: <prefix>/bin)
  --dry-run       Preview files that would be removed without deleting them
  -h, --help      Show this help message
EOF
}

for arg in "$@"; do
    if [ "${arg}" = "-h" ] || [ "${arg}" = "--help" ]; then
        usage
        exit 0
    fi
done

if [ ! -f "${INSTALLER}" ]; then
    printf '[terlg] ERROR: installer not found at %s\n' "${INSTALLER}" >&2
    exit 1
fi

exec bash "${INSTALLER}" --uninstall "$@"
