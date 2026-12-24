#!/usr/bin/env bash
set -euo pipefail
IFS=$'\n\t'

SCRIPT_DIR="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -P -- "${SCRIPT_DIR}/../.." && pwd)"

BINARY="${REPO_ROOT}/build/terlg"
OUT_DIR="${REPO_ROOT}/dist"
DEB_ARCH=""
VERSION=""
STAGE_DIR=""

cleanup() {
    if [ -n "${STAGE_DIR}" ] && [ -d "${STAGE_DIR}" ]; then
        rm -rf "${STAGE_DIR}"
    fi
}
trap cleanup EXIT HUP INT TERM

usage() {
    cat <<'EOF'
Usage: packaging/debian/build-deb.sh [OPTIONS]

Build a Debian/Ubuntu/Kubuntu .deb package for TERLG.

Options:
  --binary PATH   Path to compiled terlg binary (default: build/terlg)
  --arch ARCH     Debian architecture (amd64, arm64; auto-detected by default)
  --out-dir DIR   Output directory for .deb package (default: dist)
  -h, --help      Show this help message
EOF
}

detect_deb_arch() {
    if command -v dpkg >/dev/null 2>&1; then
        dpkg --print-architecture
        return 0
    fi
    case "$(uname -m)" in
        x86_64|amd64) printf 'amd64' ;;
        aarch64|arm64) printf 'arm64' ;;
        *) uname -m ;;
    esac
}

main() {
    while [ "$#" -gt 0 ]; do
        case "$1" in
            --binary)
                shift
                [ "$#" -gt 0 ] || { printf 'Error: --binary requires a path.\n' >&2; exit 2; }
                BINARY="$1"
                ;;
            --arch)
                shift
                [ "$#" -gt 0 ] || { printf 'Error: --arch requires a value.\n' >&2; exit 2; }
                DEB_ARCH="$1"
                ;;
            --out-dir)
                shift
                [ "$#" -gt 0 ] || { printf 'Error: --out-dir requires a path.\n' >&2; exit 2; }
                OUT_DIR="$1"
                ;;
            -h|--help) usage; exit 0 ;;
            *)
                printf 'Error: unknown option: %s\n' "$1" >&2
                usage >&2
                exit 2
                ;;
        esac
        shift
    done

    command -v dpkg-deb >/dev/null 2>&1 || {
        printf 'Error: dpkg-deb is required to build .deb packages.\n' >&2
        exit 1
    }

    [ -f "${BINARY}" ] || {
        printf 'Error: binary not found at %s (build TERLG first or pass --binary).\n' "${BINARY}" >&2
        exit 1
    }

    VERSION="$(tr -d ' \t\r\n' < "${REPO_ROOT}/VERSION")"
    if [ -z "${DEB_ARCH}" ]; then
        DEB_ARCH="$(detect_deb_arch)"
    fi

    STAGE_DIR="$(mktemp -d "${TMPDIR:-/tmp}/terlg-deb.XXXXXX")"
    local stage="${STAGE_DIR}"

    mkdir -p \
        "${stage}/DEBIAN" \
        "${stage}/usr/bin" \
        "${stage}/usr/share/bash-completion/completions" \
        "${stage}/usr/share/fish/vendor_completions.d" \
        "${stage}/usr/share/doc/terlg"
    find "${stage}" -type d -exec chmod 0755 {} +

    install -m 0755 "${BINARY}" "${stage}/usr/bin/terlg"
    install -m 0644 "${REPO_ROOT}/shell/completions/terlg.bash" \
        "${stage}/usr/share/bash-completion/completions/terlg"
    install -m 0644 "${REPO_ROOT}/shell/completions/terlg.fish" \
        "${stage}/usr/share/fish/vendor_completions.d/terlg.fish"
    install -m 0644 "${SCRIPT_DIR}/copyright" "${stage}/usr/share/doc/terlg/copyright"
    install -m 0644 "${REPO_ROOT}/README.md" "${stage}/usr/share/doc/terlg/README.md"

    local installed_size
    installed_size="$(du -sk "${stage}/usr" | awk '{print $1}')"

    sed \
        -e "s/@VERSION@/${VERSION}/g" \
        -e "s/@DEB_ARCH@/${DEB_ARCH}/g" \
        -e "s/@INSTALLED_SIZE@/${installed_size}/g" \
        "${SCRIPT_DIR}/control.in" > "${stage}/DEBIAN/control"
    chmod 0644 "${stage}/DEBIAN/control"

    mkdir -p "${OUT_DIR}"
    local output_deb="${OUT_DIR}/terlg_${VERSION}_${DEB_ARCH}.deb"

    if dpkg-deb --help 2>&1 | grep -q -- '--root-owner-group'; then
        dpkg-deb --root-owner-group --build "${stage}" "${output_deb}"
    else
        dpkg-deb --build "${stage}" "${output_deb}"
    fi

    printf 'Created Debian package: %s\n' "${output_deb}"
}

main "$@"
