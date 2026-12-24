#!/usr/bin/env bash
set -euo pipefail
IFS=$'\n\t'

SCRIPT_DIR="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -P -- "${SCRIPT_DIR}/../.." && pwd)"

BINARY="${REPO_ROOT}/build/terlg"
OUT_DIR="${REPO_ROOT}/dist"
DEB_ARCH=""
VERSION=""
REVISION="1"
LIBC_MIN="2.35"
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

Build a Debian/Ubuntu/Kubuntu .deb package for TERLG using universal XZ compression.

Options:
  --binary PATH      Path to compiled terlg binary (default: build/terlg)
  --arch ARCH        Debian architecture (amd64, arm64; auto-detected by default)
  --version VER      Upstream version override (default: read from VERSION file)
  --revision REV     Debian package revision (default: 1, producing VER-REV)
  --libc-min VER     Minimum libc6 version dependency (default: 2.35)
  --out-dir DIR      Output directory for .deb package (default: dist)
  -h, --help         Show this help message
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

rfc2822_date() {
    if [ -n "${SOURCE_DATE_EPOCH:-}" ]; then
        LC_ALL=C date -u -d "@${SOURCE_DATE_EPOCH}" -R
    else
        LC_ALL=C date -u -R
    fi
}

verify_elf_arch() {
    local bin="$1"
    local deb_arch="$2"
    command -v file >/dev/null 2>&1 || return 0
    local desc
    desc="$(file -Lb "${bin}" 2>/dev/null || true)"
    case "${desc}" in
        ELF*)
            case "${deb_arch}" in
                amd64)
                    if ! printf '%s' "${desc}" | grep -q 'x86-64'; then
                        printf 'Error: ELF binary architecture mismatch for amd64: %s\n' "${desc}" >&2
                        exit 1
                    fi
                    ;;
                arm64)
                    if ! printf '%s' "${desc}" | grep -Eq 'ARM aarch64|aarch64'; then
                        printf 'Error: ELF binary architecture mismatch for arm64: %s\n' "${desc}" >&2
                        exit 1
                    fi
                    ;;
            esac
            ;;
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
            --version)
                shift
                [ "$#" -gt 0 ] || { printf 'Error: --version requires a value.\n' >&2; exit 2; }
                VERSION="$1"
                ;;
            --revision)
                shift
                [ "$#" -gt 0 ] || { printf 'Error: --revision requires a value.\n' >&2; exit 2; }
                REVISION="$1"
                ;;
            --libc-min)
                shift
                [ "$#" -gt 0 ] || { printf 'Error: --libc-min requires a value.\n' >&2; exit 2; }
                LIBC_MIN="$1"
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
    command -v gzip >/dev/null 2>&1 || {
        printf 'Error: gzip is required to compress Debian documentation and man pages.\n' >&2
        exit 1
    }
    command -v md5sum >/dev/null 2>&1 || {
        printf 'Error: md5sum is required to generate DEBIAN/md5sums.\n' >&2
        exit 1
    }

    [ -f "${BINARY}" ] || {
        printf 'Error: binary not found at %s (build TERLG first or pass --binary).\n' "${BINARY}" >&2
        exit 1
    }

    if [ -z "${VERSION}" ]; then
        VERSION="$(tr -d ' \t\r\n' < "${REPO_ROOT}/VERSION")"
    fi
    VERSION="${VERSION#v}"

    if [[ ! "${VERSION}" =~ ^[0-9]+\.[0-9]+\.[0-9]+([~.+A-Za-z0-9-]+)?$ ]]; then
        printf 'Error: invalid upstream version: %s\n' "${VERSION}" >&2
        exit 1
    fi
    if [[ ! "${REVISION}" =~ ^[0-9A-Za-z.+~]+$ ]]; then
        printf 'Error: invalid Debian revision: %s\n' "${REVISION}" >&2
        exit 1
    fi
    if [[ ! "${LIBC_MIN}" =~ ^[0-9]+\.[0-9]+([.0-9]+)?$ ]]; then
        printf 'Error: invalid libc6 minimum version: %s\n' "${LIBC_MIN}" >&2
        exit 1
    fi

    if [ -z "${DEB_ARCH}" ]; then
        DEB_ARCH="$(detect_deb_arch)"
    fi
    if [[ ! "${DEB_ARCH}" =~ ^[a-z0-9-]+$ ]]; then
        printf 'Error: invalid Debian architecture: %s\n' "${DEB_ARCH}" >&2
        exit 1
    fi

    verify_elf_arch "${BINARY}" "${DEB_ARCH}"

    local deb_version="${VERSION}-${REVISION}"

    STAGE_DIR="$(mktemp -d "${TMPDIR:-/tmp}/terlg-deb.XXXXXX")"
    local stage="${STAGE_DIR}"

    mkdir -p \
        "${stage}/DEBIAN" \
        "${stage}/usr/bin" \
        "${stage}/usr/share/bash-completion/completions" \
        "${stage}/usr/share/fish/vendor_completions.d" \
        "${stage}/usr/share/doc/terlg" \
        "${stage}/usr/share/man/man1"
    find "${stage}" -type d -exec chmod 0755 {} +

    install -m 0755 "${BINARY}" "${stage}/usr/bin/terlg"
    install -m 0644 "${REPO_ROOT}/shell/completions/terlg.bash" \
        "${stage}/usr/share/bash-completion/completions/terlg"
    install -m 0644 "${REPO_ROOT}/shell/completions/terlg.fish" \
        "${stage}/usr/share/fish/vendor_completions.d/terlg.fish"
    install -m 0644 "${SCRIPT_DIR}/copyright" "${stage}/usr/share/doc/terlg/copyright"
    install -m 0644 "${REPO_ROOT}/README.md" "${stage}/usr/share/doc/terlg/README.md"

    # Compress man page reproducibly (-9n omits filename and timestamp in gzip header)
    gzip -9n -c "${SCRIPT_DIR}/terlg.1" > "${stage}/usr/share/man/man1/terlg.1.gz"
    chmod 0644 "${stage}/usr/share/man/man1/terlg.1.gz"

    # Generate Debian changelog reproducibly
    local build_date
    build_date="$(rfc2822_date)"
    {
        printf 'terlg (%s) stable; urgency=medium\n\n' "${deb_version}"
        printf '  * Upstream release %s (Debian packaging revision %s).\n\n' "${VERSION}" "${REVISION}"
        printf ' -- Sopanhaa <laysopanha28@gmail.com>  %s\n' "${build_date}"
    } | gzip -9n > "${stage}/usr/share/doc/terlg/changelog.Debian.gz"
    chmod 0644 "${stage}/usr/share/doc/terlg/changelog.Debian.gz"

    local installed_size
    installed_size="$(du -sk "${stage}/usr" | awk '{print $1}')"

    sed \
        -e "s|@DEB_VERSION@|${deb_version}|g" \
        -e "s|@DEB_ARCH@|${DEB_ARCH}|g" \
        -e "s|@LIBC_MIN@|${LIBC_MIN}|g" \
        -e "s|@INSTALLED_SIZE@|${installed_size}|g" \
        "${SCRIPT_DIR}/control.in" > "${stage}/DEBIAN/control"
    chmod 0644 "${stage}/DEBIAN/control"

    # Generate DEBIAN/md5sums deterministically for all packaged files under usr/
    (
        cd "${stage}"
        find usr -type f -print | LC_ALL=C sort | while IFS= read -r relpath; do
            md5sum -- "${relpath}"
        done
    ) > "${stage}/DEBIAN/md5sums"
    chmod 0644 "${stage}/DEBIAN/md5sums"

    # Clamp file timestamps when SOURCE_DATE_EPOCH is set for reproducible .deb builds
    if [ -n "${SOURCE_DATE_EPOCH:-}" ]; then
        find "${stage}" -exec touch -h -d "@${SOURCE_DATE_EPOCH}" {} +
    fi

    mkdir -p "${OUT_DIR}"
    local output_deb="${OUT_DIR}/terlg_${deb_version}_${DEB_ARCH}.deb"

    local dpkg_args=(-Zxz)
    if dpkg-deb --help 2>&1 | grep -q -- '--root-owner-group'; then
        dpkg_args+=(--root-owner-group)
    fi
    dpkg-deb "${dpkg_args[@]}" --build "${stage}" "${output_deb}"

    printf 'Created Debian package: %s\n' "${output_deb}"
}

main "$@"
