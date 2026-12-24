#!/usr/bin/env bash
set -euo pipefail
IFS=$'\n\t'

SCRIPT_DIR="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -P -- "${SCRIPT_DIR}/../.." && pwd)"

OUT_DIR="${REPO_ROOT}/dist/arch"
MODE="local"
SHA256=""
RUN_MAKEPKG=0
STAGE_DIR=""

cleanup() {
    if [ -n "${STAGE_DIR}" ] && [ -d "${STAGE_DIR}" ]; then
        rm -rf "${STAGE_DIR}"
    fi
}
trap cleanup EXIT HUP INT TERM

usage() {
    cat <<'EOF'
Usage: packaging/arch/build-pkgbuild.sh [OPTIONS]

Render an Arch Linux / EndeavourOS / Manjaro PKGBUILD from VERSION.

Options:
  --local         Package from a freshly generated local source tarball with real SHA-256 (default)
  --release       Generate PKGBUILD pointing at GitHub tag tarball v<VERSION>.tar.gz
  --sha256 HASH   SHA-256 checksum for --release source tarball (default: SKIP if omitted)
  --out-dir DIR   Output directory for generated PKGBUILD (default: dist/arch)
  --build         Run makepkg after generating PKGBUILD (requires Arch makepkg)
  -h, --help      Show this help message
EOF
}

main() {
    while [ "$#" -gt 0 ]; do
        case "$1" in
            --local) MODE="local" ;;
            --release) MODE="release" ;;
            --sha256)
                shift
                [ "$#" -gt 0 ] || { printf 'Error: --sha256 requires a digest.\n' >&2; exit 2; }
                SHA256="$1"
                ;;
            --out-dir)
                shift
                [ "$#" -gt 0 ] || { printf 'Error: --out-dir requires a path.\n' >&2; exit 2; }
                OUT_DIR="$1"
                ;;
            --build) RUN_MAKEPKG=1 ;;
            -h|--help) usage; exit 0 ;;
            *)
                printf 'Error: unknown option: %s\n' "$1" >&2
                usage >&2
                exit 2
                ;;
        esac
        shift
    done

    local version
    version="$(tr -d ' \t\r\n' < "${REPO_ROOT}/VERSION")"
    mkdir -p "${OUT_DIR}"

    local source_entry=""
    local sum_entry=""

    if [ "${MODE}" = "local" ]; then
        local tar_name="terlg-${version}.tar.gz"
        local tar_path="${OUT_DIR}/${tar_name}"
        STAGE_DIR="$(mktemp -d "${TMPDIR:-/tmp}/terlg-arch-src.XXXXXX")"
        local stage="${STAGE_DIR}"

        mkdir -p "${stage}/terlg-${version}"
        cp -R \
            "${REPO_ROOT}/CMakeLists.txt" \
            "${REPO_ROOT}/LICENSE" \
            "${REPO_ROOT}/Makefile" \
            "${REPO_ROOT}/README.md" \
            "${REPO_ROOT}/VERSION" \
            "${REPO_ROOT}/include" \
            "${REPO_ROOT}/shell" \
            "${REPO_ROOT}/src" \
            "${REPO_ROOT}/tests" \
            "${stage}/terlg-${version}/"

        tar --sort=name --owner=0 --group=0 --numeric-owner \
            -C "${stage}" -czf "${tar_path}" "terlg-${version}"

        source_entry="${tar_name}"
        sum_entry="$(sha256sum "${tar_path}" | awk '{print $1}')"
    else
        source_entry="terlg-${version}.tar.gz::https://github.com/Sopanhaa/terlg/archive/refs/tags/v${version}.tar.gz"
        sum_entry="${SHA256:-SKIP}"
    fi

    local pkgbuild="${OUT_DIR}/PKGBUILD"
    sed \
        -e "s|@VERSION@|${version}|g" \
        -e "s|@SOURCE@|${source_entry}|g" \
        -e "s|@SHA256@|${sum_entry}|g" \
        "${SCRIPT_DIR}/PKGBUILD.in" > "${pkgbuild}"

    bash -n "${pkgbuild}"
    printf 'Generated PKGBUILD: %s\n' "${pkgbuild}"

    if [ "${RUN_MAKEPKG}" -eq 1 ]; then
        command -v makepkg >/dev/null 2>&1 || {
            printf 'Error: makepkg is not installed (run on Arch Linux / EndeavourOS / Manjaro).\n' >&2
            exit 1
        }
        (cd "${OUT_DIR}" && makepkg -sf)
    fi
}

main "$@"
