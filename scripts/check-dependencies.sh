#!/usr/bin/env bash
set -euo pipefail
IFS=$'\n\t'

MODE="runtime"
QUIET=0
PRINT_INSTALL_CMD=0

usage() {
    cat <<'EOF'
Usage: check-dependencies.sh [OPTIONS]

Check Linux environment, runtime dependencies, build tools, and TERLG installation.

Options:
  --runtime       Check required runtime dependencies (default)
  --build         Check source-build toolchain dependencies
  --all           Check both runtime and build dependencies
  --install-cmd   Print suggested package-manager install command for missing deps
  --quiet         Suppress informational output (exit code only)
  -h, --help      Show this help message
EOF
}

log() {
    if [ "${QUIET}" -eq 0 ]; then
        printf '%s\n' "$*"
    fi
}

detect_os() {
    printf '%s' "${TERLG_OS_OVERRIDE:-$(uname -s)}"
}

detect_arch() {
    local raw="${TERLG_ARCH_OVERRIDE:-$(uname -m)}"
    case "${raw}" in
        x86_64|amd64) printf '%s' "x86_64" ;;
        aarch64|arm64) printf '%s' "aarch64" ;;
        *) printf '%s' "${raw}" ;;
    esac
}

DISTRO_ID="unknown"
DISTRO_LIKE=""
DISTRO_NAME="Linux"
PKG_MANAGER="unknown"

detect_distro() {
    local os_release="${TERLG_OS_RELEASE:-/etc/os-release}"
    if [ -r "${os_release}" ]; then
        local line key val
        while IFS= read -r line || [ -n "${line}" ]; do
            case "${line}" in
                ID=*)
                    val="${line#ID=}"
                    val="${val%\"}"
                    val="${val#\"}"
                    DISTRO_ID="${val}"
                    ;;
                ID_LIKE=*)
                    val="${line#ID_LIKE=}"
                    val="${val%\"}"
                    val="${val#\"}"
                    DISTRO_LIKE="${val}"
                    ;;
                PRETTY_NAME=*)
                    val="${line#PRETTY_NAME=}"
                    val="${val%\"}"
                    val="${val#\"}"
                    DISTRO_NAME="${val}"
                    ;;
            esac
        done < "${os_release}"
    fi
}

detect_pkg_manager() {
    local pm
    for pm in apt-get dnf yum pacman zypper apk xbps-install; do
        if command -v "${pm}" >/dev/null 2>&1; then
            PKG_MANAGER="${pm}"
            return 0
        fi
    done
    PKG_MANAGER="unknown"
}

package_install_command() {
    local want_runtime="$1"
    local want_build="$2"
    local pkgs=()
    local joined=""

    case "${PKG_MANAGER}" in
        apt-get)
            if [ "${want_runtime}" -eq 1 ]; then pkgs+=(libdbus-1-3 curl tar coreutils); fi
            if [ "${want_build}" -eq 1 ]; then pkgs+=(build-essential pkg-config libdbus-1-dev cmake git); fi
            joined="$(IFS=' '; printf '%s' "${pkgs[*]}")"
            printf 'sudo apt-get update && sudo apt-get install -y %s' "${joined}"
            ;;
        dnf)
            if [ "${want_runtime}" -eq 1 ]; then pkgs+=(dbus-libs curl tar coreutils); fi
            if [ "${want_build}" -eq 1 ]; then pkgs+=(gcc pkgconf-pkg-config dbus-devel make cmake git); fi
            joined="$(IFS=' '; printf '%s' "${pkgs[*]}")"
            printf 'sudo dnf install -y %s' "${joined}"
            ;;
        yum)
            if [ "${want_runtime}" -eq 1 ]; then pkgs+=(dbus-libs curl tar coreutils); fi
            if [ "${want_build}" -eq 1 ]; then pkgs+=(gcc pkgconf-pkg-config dbus-devel make cmake git); fi
            joined="$(IFS=' '; printf '%s' "${pkgs[*]}")"
            printf 'sudo yum install -y %s' "${joined}"
            ;;
        pacman)
            if [ "${want_runtime}" -eq 1 ]; then pkgs+=(dbus curl tar coreutils); fi
            if [ "${want_build}" -eq 1 ]; then pkgs+=(base-devel dbus cmake git); fi
            joined="$(IFS=' '; printf '%s' "${pkgs[*]}")"
            printf 'sudo pacman -S --needed %s' "${joined}"
            ;;
        zypper)
            if [ "${want_runtime}" -eq 1 ]; then pkgs+=(libdbus-1-3 curl tar coreutils); fi
            if [ "${want_build}" -eq 1 ]; then pkgs+=(gcc pkg-config dbus-1-devel make cmake git); fi
            joined="$(IFS=' '; printf '%s' "${pkgs[*]}")"
            printf 'sudo zypper install -y %s' "${joined}"
            ;;
        apk)
            if [ "${want_runtime}" -eq 1 ]; then pkgs+=(dbus-libs curl tar coreutils); fi
            if [ "${want_build}" -eq 1 ]; then pkgs+=(build-base pkgconf dbus-dev cmake git); fi
            joined="$(IFS=' '; printf '%s' "${pkgs[*]}")"
            printf 'sudo apk add %s' "${joined}"
            ;;
        *)
            printf '# Install required packages using your distribution package manager: libdbus-1 curl (and a C17 compiler, pkg-config, D-Bus development files, and make/cmake for building)'
            ;;
    esac
}

check_cmd() {
    local name="$1"
    local required="$2"
    if command -v "${name}" >/dev/null 2>&1; then
        local path
        path="$(command -v "${name}")"
        log "  [OK]       ${name}: ${path}"
        return 0
    fi
    if [ "${required}" -eq 1 ]; then
        log "  [MISSING]  ${name}"
        return 1
    fi
    log "  [OPTIONAL] ${name}: not installed"
    return 0
}

# Succeeds when the D-Bus client library that terlg links to is installed.
has_libdbus() {
    local lib
    for lib in /usr/lib/libdbus-1.so.3 /usr/lib64/libdbus-1.so.3 /usr/lib/*/libdbus-1.so.3 \
        /lib/libdbus-1.so.3 /lib64/libdbus-1.so.3 /lib/*/libdbus-1.so.3; do
        if [ -e "${lib}" ]; then return 0; fi
    done
    ldconfig -p 2>/dev/null | grep -q 'libdbus-1\.so\.3'
}

main() {
    while [ "$#" -gt 0 ]; do
        case "$1" in
            --runtime) MODE="runtime" ;;
            --build) MODE="build" ;;
            --all) MODE="all" ;;
            --install-cmd) PRINT_INSTALL_CMD=1 ;;
            --quiet) QUIET=1 ;;
            -h|--help) usage; exit 0 ;;
            *)
                printf 'check-dependencies.sh: unknown option: %s\n' "$1" >&2
                usage >&2
                exit 2
                ;;
        esac
        shift
    done

    local os_name arch
    os_name="$(detect_os)"
    arch="$(detect_arch)"
    detect_distro
    detect_pkg_manager

    if [ "${PRINT_INSTALL_CMD}" -eq 1 ]; then
        local r=0 b=0
        case "${MODE}" in
            runtime) r=1 ;;
            build) b=1 ;;
            all) r=1; b=1 ;;
        esac
        package_install_command "${r}" "${b}"
        printf '\n'
        exit 0
    fi

    log "TERLG System & Dependency Check"
    log "  OS:              ${os_name}"
    log "  Distribution:    ${DISTRO_NAME} (id=${DISTRO_ID}${DISTRO_LIKE:+, like=${DISTRO_LIKE}})"
    log "  Architecture:    ${arch}"
    log "  Package manager: ${PKG_MANAGER}"

    local missing_runtime=0
    local missing_build=0

    if [ "${os_name}" != "Linux" ]; then
        log "  [ERROR]    TERLG supports Linux only (detected: ${os_name})."
        exit 1
    fi

    if [ "${MODE}" = "runtime" ] || [ "${MODE}" = "all" ]; then
        log ""
        log "Runtime dependencies:"
        if has_libdbus; then
            log "  [OK]       libdbus-1: installed"
        else
            log "  [MISSING]  libdbus-1"
            missing_runtime=1
        fi
        check_cmd curl 1 || missing_runtime=1
        check_cmd tar 0 || true
        if command -v sha256sum >/dev/null 2>&1; then
            log "  [OK]       sha256sum: $(command -v sha256sum)"
        elif command -v shasum >/dev/null 2>&1; then
            log "  [OK]       shasum: $(command -v shasum)"
        else
            log "  [OPTIONAL] sha256sum/shasum: not installed (required by installer)"
        fi
    fi

    if [ "${MODE}" = "build" ] || [ "${MODE}" = "all" ]; then
        log ""
        log "Build dependencies:"
        if command -v gcc >/dev/null 2>&1; then
            log "  [OK]       C compiler: $(command -v gcc)"
        elif command -v clang >/dev/null 2>&1; then
            log "  [OK]       C compiler: $(command -v clang)"
        elif command -v cc >/dev/null 2>&1; then
            log "  [OK]       C compiler: $(command -v cc)"
        else
            log "  [MISSING]  C17 compiler (gcc, clang, or cc)"
            missing_build=1
        fi
        check_cmd pkg-config 1 || missing_build=1
        if pkg-config --exists dbus-1 2>/dev/null; then
            log "  [OK]       D-Bus development files: $(pkg-config --modversion dbus-1)"
        else
            log "  [MISSING]  D-Bus development files (dbus-1.pc)"
            missing_build=1
        fi
        check_cmd make 1 || missing_build=1
        check_cmd cmake 0 || true
        check_cmd git 0 || true
    fi

    log ""
    log "Installation status:"
    if command -v terlg >/dev/null 2>&1; then
        local terlg_path terlg_ver
        terlg_path="$(command -v terlg)"
        terlg_ver="$("${terlg_path}" --version 2>/dev/null || printf 'unknown')"
        log "  [OK]       terlg: ${terlg_path} (${terlg_ver})"
    elif [ -x "${HOME}/.local/bin/terlg" ]; then
        local local_ver
        local_ver="$("${HOME}/.local/bin/terlg" --version 2>/dev/null || printf 'unknown')"
        log "  [WARN]     terlg installed at ${HOME}/.local/bin/terlg (${local_ver}), but ${HOME}/.local/bin is not in PATH"
    else
        log "  [INFO]     terlg is not currently installed in PATH"
    fi

    case ":${PATH}:" in
        *":${HOME}/.local/bin:"*)
            log "  [OK]       ${HOME}/.local/bin is in PATH"
            ;;
        *)
            log "  [INFO]     ${HOME}/.local/bin is not currently in PATH"
            ;;
    esac

    if [ "${missing_runtime}" -ne 0 ] || [ "${missing_build}" -ne 0 ]; then
        log ""
        log "Missing required dependencies detected. Suggested install command:"
        log "  $(package_install_command "${missing_runtime}" "${missing_build}")"
        exit 1
    fi

    log ""
    log "All checked required dependencies are available."
}

main "$@"
