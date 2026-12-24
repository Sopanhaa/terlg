#!/usr/bin/env bash
set -euo pipefail
IFS=$'\n\t'

SCRIPT_DIR="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -P -- "${SCRIPT_DIR}/.." && pwd)"
INSTALLER="${REPO_ROOT}/install.sh"

if [ ! -f "${INSTALLER}" ]; then
    printf '[terlg] ERROR: installer not found at %s\n' "${INSTALLER}" >&2
    exit 1
fi

exec bash "${INSTALLER}" --repo-dir "${REPO_ROOT}" "$@"
