#!/usr/bin/env bash
# TERLG Universal Linux Installer
# Supports curl, wget, and local Git repository installation with SHA-256 verification.
set -euo pipefail
IFS=$'\n\t'

TMP_DIR=""

cleanup() {
    if [ -n "${TMP_DIR}" ] && [ -d "${TMP_DIR}" ]; then
        rm -rf "${TMP_DIR}"
    fi
}
trap cleanup EXIT HUP INT TERM

main() {
    local REPO="${TERLG_REPO:-Sopanhaa/terlg}"
    local MODE="install"
    local REQUESTED_VERSION=""
    local SYSTEM_WIDE=0
    local PREFIX=""
    local BIN_DIR=""
    local FROM_SOURCE=0
    local ALLOW_SOURCE_FALLBACK=0
    local REINSTALL=0
    local INSTALL_COMPLETIONS=1
    local DRY_RUN=0
    local STRICT_DEPS=0
    local REPO_DIR=""

    # -------------------------------------------------------------------------
    # Logging helpers
    # -------------------------------------------------------------------------
    info()  { printf '[terlg] %s\n' "$*"; }
    ok()    { printf '[terlg] OK: %s\n' "$*"; }
    warn()  { printf '[terlg] WARNING: %s\n' "$*" >&2; }
    err()   { printf '[terlg] ERROR: %s\n' "$*" >&2; }
    die()   { err "$*"; exit 1; }

    usage() {
        cat <<'EOF'
TERLG Universal Linux Installer

Usage:
  install.sh [OPTIONS]
  curl -fsSL https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash
  curl -fsSL https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash -s -- [OPTIONS]
  wget -qO- https://raw.githubusercontent.com/Sopanhaa/terlg/main/install.sh | bash

Modes:
  (default)                Install latest stable TERLG release
  --update                 Upgrade TERLG to the latest (or --version) release
  --reinstall              Reinstall TERLG even if the same version is installed
  --uninstall              Safely remove TERLG-owned files
  --check                  Check dependencies, platform, and installation status

Options:
  --version VERSION        Install a specific version (e.g. v1.0.0 or 1.0.0)
  --system                 Install system-wide to /usr/local (requests sudo if needed)
  --prefix DIR             Install under custom prefix (default: ~/.local)
  --bin-dir DIR            Override binary directory (default: <prefix>/bin)
  --from-source            Build and install from source instead of precompiled binary
  --allow-source-fallback  Automatically build from source if no compatible binary exists
  --repo-dir DIR           Use an existing local TERLG checkout for --from-source
  --no-completions         Skip installing Bash and Fish completions
  --strict-deps            Fail installation if runtime dependencies (libdbus/curl) are missing
  --dry-run                Show planned actions without modifying files
  -h, --help               Show this help message
EOF
    }

    # -------------------------------------------------------------------------
    # Argument parsing
    # -------------------------------------------------------------------------
    while [ "$#" -gt 0 ]; do
        case "$1" in
            --update) MODE="update" ;;
            --uninstall) MODE="uninstall" ;;
            --check) MODE="check" ;;
            --reinstall) REINSTALL=1 ;;
            --version)
                shift
                [ "$#" -gt 0 ] || die "--version requires a value (e.g. v1.0.0)."
                REQUESTED_VERSION="$1"
                ;;
            --version=*)
                REQUESTED_VERSION="${1#--version=}"
                [ -n "${REQUESTED_VERSION}" ] || die "--version requires a nonempty value."
                ;;
            --system) SYSTEM_WIDE=1 ;;
            --prefix)
                shift
                [ "$#" -gt 0 ] || die "--prefix requires a directory path."
                PREFIX="$1"
                ;;
            --prefix=*)
                PREFIX="${1#--prefix=}"
                [ -n "${PREFIX}" ] || die "--prefix requires a nonempty path."
                ;;
            --bin-dir)
                shift
                [ "$#" -gt 0 ] || die "--bin-dir requires a directory path."
                BIN_DIR="$1"
                ;;
            --bin-dir=*)
                BIN_DIR="${1#--bin-dir=}"
                [ -n "${BIN_DIR}" ] || die "--bin-dir requires a nonempty path."
                ;;
            --from-source) FROM_SOURCE=1 ;;
            --allow-source-fallback) ALLOW_SOURCE_FALLBACK=1 ;;
            --repo-dir)
                shift
                [ "$#" -gt 0 ] || die "--repo-dir requires a directory path."
                REPO_DIR="$1"
                ;;
            --repo-dir=*)
                REPO_DIR="${1#--repo-dir=}"
                ;;
            --no-completions) INSTALL_COMPLETIONS=0 ;;
            --strict-deps) STRICT_DEPS=1 ;;
            --dry-run) DRY_RUN=1 ;;
            -h|--help) usage; exit 0 ;;
            *) die "Unknown option: $1 (use --help for usage)" ;;
        esac
        shift
    done

    # Validate repository slug
    if [[ ! "${REPO}" =~ ^[A-Za-z0-9._-]+/[A-Za-z0-9._-]+$ ]]; then
        die "Invalid TERLG_REPO format: ${REPO}"
    fi

    # Resolve target paths
    if [ -z "${PREFIX}" ]; then
        if [ "${SYSTEM_WIDE}" -eq 1 ]; then
            PREFIX="/usr/local"
        else
            PREFIX="${HOME}/.local"
        fi
    fi
    PREFIX="${PREFIX%/}"
    [ -n "${PREFIX}" ] || die "Install prefix cannot be root '/'."

    if [ -z "${BIN_DIR}" ]; then
        BIN_DIR="${PREFIX}/bin"
    fi
    BIN_DIR="${BIN_DIR%/}"
    [ -n "${BIN_DIR}" ] || die "Binary directory cannot be empty."

    local STATE_DIR="${PREFIX}/share/terlg"
    local MANIFEST_FILE="${STATE_DIR}/install-manifest.txt"
    local BASH_COMP_DIR="${PREFIX}/share/bash-completion/completions"
    local FISH_COMP_DIR
    if [ "${SYSTEM_WIDE}" -eq 0 ] && [ "${PREFIX}" = "${HOME}/.local" ]; then
        FISH_COMP_DIR="${XDG_CONFIG_HOME:-${HOME}/.config}/fish/completions"
    else
        FISH_COMP_DIR="${PREFIX}/share/fish/vendor_completions.d"
    fi

    # -------------------------------------------------------------------------
    # Platform detection
    # -------------------------------------------------------------------------
    local OS_NAME RAW_ARCH ARCH DISTRO_ID DISTRO_NAME PKG_MANAGER
    OS_NAME="${TERLG_OS_OVERRIDE:-$(uname -s)}"
    RAW_ARCH="${TERLG_ARCH_OVERRIDE:-$(uname -m)}"
    DISTRO_ID="unknown"
    DISTRO_NAME="Linux"
    PKG_MANAGER="unknown"

    case "${RAW_ARCH}" in
        x86_64|amd64) ARCH="x86_64" ;;
        aarch64|arm64) ARCH="aarch64" ;;
        *) ARCH="${RAW_ARCH}" ;;
    esac

    local os_release="${TERLG_OS_RELEASE:-/etc/os-release}"
    if [ -r "${os_release}" ]; then
        local line val
        while IFS= read -r line || [ -n "${line}" ]; do
            case "${line}" in
                ID=*)
                    val="${line#ID=}"
                    val="${val%\"}"
                    val="${val#\"}"
                    DISTRO_ID="${val}"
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

    local pm
    for pm in apt-get dnf yum pacman zypper apk xbps-install; do
        if command -v "${pm}" >/dev/null 2>&1; then
            PKG_MANAGER="${pm}"
            break
        fi
    done

    # Succeeds when the D-Bus client library that terlg links to is installed.
    has_libdbus() {
        local lib
        for lib in /usr/lib/libdbus-1.so.3 /usr/lib64/libdbus-1.so.3 /usr/lib/*/libdbus-1.so.3 \
            /lib/libdbus-1.so.3 /lib64/libdbus-1.so.3 /lib/*/libdbus-1.so.3; do
            if [ -e "${lib}" ]; then return 0; fi
        done
        ldconfig -p 2>/dev/null | grep -q 'libdbus-1\.so\.3'
    }

    suggest_install_cmd() {
        local kind="$1"
        case "${PKG_MANAGER}" in
            apt-get)
                if [ "${kind}" = "build" ]; then
                    printf 'sudo apt-get update && sudo apt-get install -y build-essential pkg-config libdbus-1-dev cmake git'
                else
                    printf 'sudo apt-get update && sudo apt-get install -y libdbus-1-3 curl'
                fi
                ;;
            dnf)
                if [ "${kind}" = "build" ]; then
                    printf 'sudo dnf install -y gcc pkgconf-pkg-config dbus-devel make cmake git'
                else
                    printf 'sudo dnf install -y dbus-libs curl'
                fi
                ;;
            yum)
                if [ "${kind}" = "build" ]; then
                    printf 'sudo yum install -y gcc pkgconf-pkg-config dbus-devel make cmake git'
                else
                    printf 'sudo yum install -y dbus-libs curl'
                fi
                ;;
            pacman)
                if [ "${kind}" = "build" ]; then
                    printf 'sudo pacman -S --needed base-devel dbus cmake git'
                else
                    printf 'sudo pacman -S --needed dbus curl'
                fi
                ;;
            zypper)
                if [ "${kind}" = "build" ]; then
                    printf 'sudo zypper install -y gcc pkg-config dbus-1-devel make cmake git'
                else
                    printf 'sudo zypper install -y libdbus-1-3 curl'
                fi
                ;;
            apk)
                if [ "${kind}" = "build" ]; then
                    printf 'sudo apk add build-base pkgconf dbus-dev cmake git'
                else
                    printf 'sudo apk add dbus-libs curl'
                fi
                ;;
            *)
                if [ "${kind}" = "build" ]; then
                    printf 'Install a C17 compiler (gcc/clang), pkg-config, the D-Bus development files, make (or cmake), and git using your package manager'
                else
                    printf 'Install the D-Bus client library (libdbus-1) and curl using your distribution package manager'
                fi
                ;;
        esac
    }

    # -------------------------------------------------------------------------
    # Privilege helper (never escalates unless --system was requested)
    # -------------------------------------------------------------------------
    local USE_SUDO=0
    check_write_access() {
        local target_dir="$1"
        local probe="${target_dir}"
        while [ ! -e "${probe}" ] && [ "${probe}" != "/" ]; do
            probe="$(dirname -- "${probe}")"
        done
        if [ -w "${probe}" ]; then
            USE_SUDO=0
            return 0
        fi
        if [ "$(id -u)" -eq 0 ]; then
            USE_SUDO=0
            return 0
        fi
        if [ "${SYSTEM_WIDE}" -eq 1 ]; then
            if command -v sudo >/dev/null 2>&1; then
                USE_SUDO=1
                info "System-wide installation to ${PREFIX} requires root privileges; using sudo."
                return 0
            fi
            die "Cannot write to ${target_dir} and sudo is not available. Re-run as root or install user-locally without --system."
        fi
        die "Directory ${target_dir} is not writable. Choose a writable --prefix or pass --system explicitly."
    }

    run_privileged() {
        if [ "${DRY_RUN}" -eq 1 ]; then
            if [ "${USE_SUDO}" -eq 1 ]; then
                info "[dry-run] sudo $*"
            else
                info "[dry-run] $*"
            fi
            return 0
        fi
        if [ "${USE_SUDO}" -eq 1 ]; then
            sudo "$@"
        else
            "$@"
        fi
    }

    # -------------------------------------------------------------------------
    # Check mode
    # -------------------------------------------------------------------------
    if [ "${MODE}" = "check" ]; then
        info "Environment & Installation Check"
        info "  OS:              ${OS_NAME}"
        info "  Distribution:    ${DISTRO_NAME} (${DISTRO_ID})"
        info "  Architecture:    ${ARCH} (raw: ${RAW_ARCH})"
        info "  Package manager: ${PKG_MANAGER}"
        info "  Target prefix:   ${PREFIX} (bin: ${BIN_DIR})"

        local missing=0
        if has_libdbus; then
            ok "Runtime dependency libdbus-1: installed"
        else
            warn "Missing runtime dependency: libdbus-1"
            missing=1
        fi
        if command -v curl >/dev/null 2>&1; then
            ok "Runtime dependency curl: $(command -v curl)"
        else
            warn "Missing runtime dependency: curl"
            missing=1
        fi

        if [ -x "${BIN_DIR}/terlg" ]; then
            ok "Installed binary: ${BIN_DIR}/terlg ($("${BIN_DIR}/terlg" --version 2>/dev/null || printf 'unknown version'))"
        elif command -v terlg >/dev/null 2>&1; then
            local found_terlg
            found_terlg="$(command -v terlg)"
            ok "Installed binary in PATH: ${found_terlg} ($("${found_terlg}" --version 2>/dev/null || printf 'unknown version'))"
        else
            info "TERLG is not installed yet."
        fi

        if [ "${missing}" -ne 0 ]; then
            warn "Install missing runtime dependencies with:"
            warn "  $(suggest_install_cmd runtime)"
            exit 1
        fi
        exit 0
    fi

    # -------------------------------------------------------------------------
    # Safe Uninstall mode (removes ONLY TERLG-owned files)
    # -------------------------------------------------------------------------
    is_safe_terlg_path() {
        local p="$1"
        [ -n "${p}" ] || return 1
        [ "${p}" != "/" ] || return 1
        [ "${p}" != "${HOME}" ] || return 1
        case "${p}" in
            /*) ;;
            *) return 1 ;;
        esac
        case "${p}" in
            *"/.."|*"/../"*|"../"*) return 1 ;;
        esac
        case "${p}" in
            */terlg|*/terlg.fish|*/terlg/install-manifest.txt) return 0 ;;
            *) return 1 ;;
        esac
    }

    verify_terlg_binary() {
        local bin_path="$1"
        [ -f "${bin_path}" ] || [ -L "${bin_path}" ] || return 1
        if [ -x "${bin_path}" ]; then
            local ver_out
            ver_out="$("${bin_path}" --version 2>/dev/null || true)"
            case "${ver_out}" in
                "terlg "*) return 0 ;;
            esac
        fi
        return 1
    }

    if [ "${MODE}" = "uninstall" ]; then
        info "Uninstalling TERLG from prefix: ${PREFIX}"
        local removed_count=0
        local files_to_remove=()

        if [ -f "${MANIFEST_FILE}" ]; then
            info "Reading install manifest: ${MANIFEST_FILE}"
            local line path
            while IFS= read -r line || [ -n "${line}" ]; do
                case "${line}" in
                    file:*)
                        path="${line#file:}"
                        if is_safe_terlg_path "${path}"; then
                            files_to_remove+=("${path}")
                        else
                            warn "Skipping non-TERLG path in manifest: ${path}"
                        fi
                        ;;
                esac
            done < "${MANIFEST_FILE}"
            files_to_remove+=("${MANIFEST_FILE}")
        else
            info "No install manifest found at ${MANIFEST_FILE}; checking standard TERLG paths safely."
            if [ -e "${BIN_DIR}/terlg" ] || [ -L "${BIN_DIR}/terlg" ]; then
                if verify_terlg_binary "${BIN_DIR}/terlg"; then
                    files_to_remove+=("${BIN_DIR}/terlg")
                else
                    warn "Refusing to remove ${BIN_DIR}/terlg: could not verify it is a TERLG binary."
                fi
            fi
            if [ -f "${BASH_COMP_DIR}/terlg" ] && grep -q "_terlg_completions" "${BASH_COMP_DIR}/terlg" 2>/dev/null; then
                files_to_remove+=("${BASH_COMP_DIR}/terlg")
            fi
            if [ -f "${FISH_COMP_DIR}/terlg.fish" ] && grep -q "__terlg_list_players" "${FISH_COMP_DIR}/terlg.fish" 2>/dev/null; then
                files_to_remove+=("${FISH_COMP_DIR}/terlg.fish")
            fi
        fi

        if [ "${#files_to_remove[@]}" -eq 0 ]; then
            info "No TERLG-owned files found to remove under ${PREFIX}."
            exit 0
        fi

        check_write_access "${BIN_DIR}"
        local item
        for item in "${files_to_remove[@]}"; do
            if [ -e "${item}" ] || [ -L "${item}" ]; then
                info "Removing ${item}"
                run_privileged rm -f -- "${item}"
                removed_count=$((removed_count + 1))
            fi
        done

        if [ -d "${STATE_DIR}" ]; then
            if [ "${DRY_RUN}" -eq 1 ]; then
                info "[dry-run] rmdir ${STATE_DIR} (if empty)"
            else
                run_privileged rmdir -- "${STATE_DIR}" 2>/dev/null || true
            fi
        fi

        if [ "${DRY_RUN}" -eq 1 ]; then
            ok "Dry run complete (${removed_count} file(s) would be removed)."
        else
            ok "Uninstalled TERLG cleanly (${removed_count} file(s) removed). User configuration was not modified."
        fi
        exit 0
    fi

    # -------------------------------------------------------------------------
    # OS validation for install / update
    # -------------------------------------------------------------------------
    if [ "${OS_NAME}" != "Linux" ]; then
        die "Unsupported operating system: ${OS_NAME}. TERLG supports Linux only."
    fi

    info "Detected Linux distribution: ${DISTRO_NAME} (${DISTRO_ID})"
    info "Detected CPU architecture:   ${ARCH} (raw: ${RAW_ARCH})"
    info "Detected package manager:    ${PKG_MANAGER}"
    info "Install prefix:              ${PREFIX} (bin: ${BIN_DIR})"

    # Check runtime dependencies early and advise clearly
    local runtime_missing=()
    if ! has_libdbus; then runtime_missing+=("libdbus-1"); fi
    if ! command -v curl >/dev/null 2>&1; then runtime_missing+=("curl"); fi
    if [ "${#runtime_missing[@]}" -gt 0 ]; then
        local missing_joined
        missing_joined="$(IFS=' '; printf '%s' "${runtime_missing[*]}")"
        warn "Missing runtime dependencies required to run terlg: ${missing_joined}"
        warn "Install them with:"
        warn "  $(suggest_install_cmd runtime)"
        if [ "${STRICT_DEPS}" -eq 1 ]; then
            die "Aborting because --strict-deps was specified and required runtime dependencies are missing."
        fi
    fi

    # -------------------------------------------------------------------------
    # Downloader and SHA-256 helpers
    # -------------------------------------------------------------------------
    local DOWNLOADER=""
    select_downloader() {
        if [ -n "${TERLG_DOWNLOADER:-}" ]; then
            if command -v "${TERLG_DOWNLOADER}" >/dev/null 2>&1; then
                DOWNLOADER="${TERLG_DOWNLOADER}"
                return 0
            fi
            die "Requested downloader '${TERLG_DOWNLOADER}' was not found in PATH."
        fi
        if command -v curl >/dev/null 2>&1; then
            DOWNLOADER="curl"
        elif command -v wget >/dev/null 2>&1; then
            DOWNLOADER="wget"
        else
            die "Neither curl nor wget is installed. Install one of them first: $(suggest_install_cmd runtime)"
        fi
    }

    download_file() {
        local url="$1"
        local dest="$2"
        if [ "${DOWNLOADER}" = "curl" ]; then
            case "${url}" in
                file://*)
                    curl -fsSL --proto '=file' -o "${dest}" -- "${url}"
                    ;;
                https://*)
                    curl -fsSL --connect-timeout 15 --max-time 120 --proto '=https' --tlsv1.2 -o "${dest}" -- "${url}"
                    ;;
                *)
                    die "Refusing to download from non-HTTPS URL: ${url}"
                    ;;
            esac
        else
            case "${url}" in
                https://*)
                    wget -q --https-only --timeout=30 -O "${dest}" -- "${url}"
                    ;;
                *)
                    die "Refusing to download from non-HTTPS URL with wget: ${url}"
                    ;;
            esac
        fi
    }

    fetch_text() {
        local url="$1"
        if [ "${DOWNLOADER}" = "curl" ]; then
            case "${url}" in
                file://*)
                    curl -fsSL --proto '=file' -- "${url}"
                    ;;
                https://*)
                    curl -fsSL --connect-timeout 15 --max-time 30 --proto '=https' --tlsv1.2 \
                        -H "Accept: application/vnd.github+json" -- "${url}"
                    ;;
                *)
                    die "Refusing to fetch non-HTTPS URL: ${url}"
                    ;;
            esac
        else
            case "${url}" in
                https://*)
                    wget -qO- --https-only --timeout=30 --header="Accept: application/vnd.github+json" -- "${url}"
                    ;;
                *)
                    die "Refusing to fetch non-HTTPS URL with wget: ${url}"
                    ;;
            esac
        fi
    }

    compute_sha256() {
        local file="$1"
        if command -v sha256sum >/dev/null 2>&1; then
            sha256sum -- "${file}" | awk '{print $1}'
        elif command -v shasum >/dev/null 2>&1; then
            shasum -a 256 -- "${file}" | awk '{print $1}'
        else
            die "Neither sha256sum nor shasum is installed; cannot verify download integrity."
        fi
    }

    normalize_version_tag() {
        local raw="$1"
        raw="${raw#v}"
        if [[ ! "${raw}" =~ ^[0-9]+\.[0-9]+\.[0-9]+([+-][0-9A-Za-z.-]+)?$ ]]; then
            die "Invalid version string '${1}'. Expected semantic version such as 1.0.0 or v1.0.0."
        fi
        printf 'v%s' "${raw}"
    }

    resolve_release_tag() {
        if [ -n "${REQUESTED_VERSION}" ]; then
            normalize_version_tag "${REQUESTED_VERSION}"
            return 0
        fi
        if [ -n "${TERLG_LATEST_VERSION:-}" ]; then
            normalize_version_tag "${TERLG_LATEST_VERSION}"
            return 0
        fi
        local api_url="${TERLG_API_URL:-https://api.github.com/repos/${REPO}/releases/latest}"
        local response
        if ! response="$(fetch_text "${api_url}" 2>/dev/null)"; then
            return 1
        fi
        local tag
        tag="$(printf '%s\n' "${response}" | sed -n 's/.*"tag_name"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n 1)"
        if [ -z "${tag}" ]; then
            return 1
        fi
        normalize_version_tag "${tag}"
    }

    installed_version() {
        local bin_path="${BIN_DIR}/terlg"
        if [ -x "${bin_path}" ]; then
            local out
            out="$("${bin_path}" --version 2>/dev/null || true)"
            case "${out}" in
                "terlg "*) printf '%s' "${out#terlg }" ; return 0 ;;
            esac
        fi
        return 1
    }

    # -------------------------------------------------------------------------
    # Atomic installation + rollback + manifest recording
    # -------------------------------------------------------------------------
    install_staged_artifacts() {
        local built_bin="$1"
        local bash_comp="$2"
        local fish_comp="$3"
        local target_ver="$4"
        local source_kind="$5"

        [ -f "${built_bin}" ] || die "Staged binary not found: ${built_bin}"
        [ -s "${built_bin}" ] || die "Staged binary is empty: ${built_bin}"

        check_write_access "${BIN_DIR}"
        run_privileged mkdir -p -- "${BIN_DIR}" "${STATE_DIR}"

        local dest_bin="${BIN_DIR}/terlg"
        local tmp_bin="${BIN_DIR}/.terlg.new.$$"
        local backup_bin="${BIN_DIR}/.terlg.bak.$$"
        local had_previous=0
        local installed_files=()

        if [ -e "${dest_bin}" ]; then
            had_previous=1
        fi

        if [ "${DRY_RUN}" -eq 1 ]; then
            info "[dry-run] Install ${built_bin} -> ${dest_bin}"
            if [ "${INSTALL_COMPLETIONS}" -eq 1 ] && [ -n "${bash_comp}" ] && [ -f "${bash_comp}" ]; then
                info "[dry-run] Install ${bash_comp} -> ${BASH_COMP_DIR}/terlg"
            fi
            if [ "${INSTALL_COMPLETIONS}" -eq 1 ] && [ -n "${fish_comp}" ] && [ -f "${fish_comp}" ]; then
                info "[dry-run] Install ${fish_comp} -> ${FISH_COMP_DIR}/terlg.fish"
            fi
            info "[dry-run] Write install manifest -> ${MANIFEST_FILE}"
            ok "Dry run complete."
            return 0
        fi

        run_privileged install -m 0755 -- "${built_bin}" "${tmp_bin}"
        if [ "${had_previous}" -eq 1 ]; then
            run_privileged cp -p -- "${dest_bin}" "${backup_bin}"
        fi

        if ! run_privileged mv -f -- "${tmp_bin}" "${dest_bin}"; then
            run_privileged rm -f -- "${tmp_bin}" "${backup_bin}"
            die "Failed to move TERLG binary into ${dest_bin}."
        fi

        # Post-install smoke verification (only after SHA-256 verification or local build)
        local verified_ver=""
        if ! verified_ver="$("${dest_bin}" --version 2>/dev/null)"; then
            warn "Installed binary failed verification ('${dest_bin} --version'). Rolling back."
            if [ "${had_previous}" -eq 1 ] && [ -e "${backup_bin}" ]; then
                run_privileged mv -f -- "${backup_bin}" "${dest_bin}"
                warn "Restored previous TERLG installation."
            else
                run_privileged rm -f -- "${dest_bin}"
            fi
            die "Installation failed post-install verification."
        fi
        if [ "${had_previous}" -eq 1 ] && [ -e "${backup_bin}" ]; then
            run_privileged rm -f -- "${backup_bin}"
        fi

        installed_files+=("${dest_bin}")

        if [ "${INSTALL_COMPLETIONS}" -eq 1 ]; then
            if [ -n "${bash_comp}" ] && [ -f "${bash_comp}" ]; then
                run_privileged mkdir -p -- "${BASH_COMP_DIR}"
                run_privileged install -m 0644 -- "${bash_comp}" "${BASH_COMP_DIR}/terlg"
                installed_files+=("${BASH_COMP_DIR}/terlg")
            fi
            if [ -n "${fish_comp}" ] && [ -f "${fish_comp}" ]; then
                run_privileged mkdir -p -- "${FISH_COMP_DIR}"
                run_privileged install -m 0644 -- "${fish_comp}" "${FISH_COMP_DIR}/terlg.fish"
                installed_files+=("${FISH_COMP_DIR}/terlg.fish")
            fi
        fi

        local manifest_tmp="${TMP_DIR}/install-manifest.txt"
        {
            printf 'app=terlg\n'
            printf 'version=%s\n' "${target_ver#v}"
            printf 'source=%s\n' "${source_kind}"
            printf 'prefix=%s\n' "${PREFIX}"
            printf 'bin_dir=%s\n' "${BIN_DIR}"
            printf 'installed_at=%s\n' "$(date -u +%Y-%m-%dT%H:%M:%SZ)"
            local f
            for f in "${installed_files[@]}"; do
                printf 'file:%s\n' "${f}"
            done
        } > "${manifest_tmp}"
        run_privileged install -m 0644 -- "${manifest_tmp}" "${MANIFEST_FILE}"

        ok "Installed ${verified_ver} to ${dest_bin}"
        check_path_guidance
    }

    check_path_guidance() {
        case ":${PATH}:" in
            *":${BIN_DIR}:"*)
                ok "${BIN_DIR} is already in your PATH. Run 'terlg --help' or 'terlg --check' to get started."
                ;;
            *)
                warn "${BIN_DIR} is not currently in your PATH."
                local shell_name
                shell_name="$(basename -- "${SHELL:-sh}")"
                info "Add ${BIN_DIR} to your PATH:"
                case "${shell_name}" in
                    fish)
                        printf '  fish_add_path "%s"\n' "${BIN_DIR}"
                        ;;
                    zsh)
                        printf '  echo '\''export PATH="%s:$PATH"'\'' >> ~/.zshrc\n' "${BIN_DIR}"
                        printf '  source ~/.zshrc\n'
                        ;;
                    bash)
                        printf '  echo '\''export PATH="%s:$PATH"'\'' >> ~/.bashrc\n' "${BIN_DIR}"
                        printf '  source ~/.bashrc\n'
                        ;;
                    *)
                        printf '  export PATH="%s:$PATH"\n' "${BIN_DIR}"
                        ;;
                esac
                ;;
        esac
    }

    # -------------------------------------------------------------------------
    # Source-build fallback implementation
    # -------------------------------------------------------------------------
    install_from_source() {
        info "Starting source build..."
        local cc_found=0
        if command -v cc >/dev/null 2>&1 || command -v gcc >/dev/null 2>&1 || command -v clang >/dev/null 2>&1; then
            cc_found=1
        fi
        if [ "${cc_found}" -eq 0 ]; then
            die "No C17 compiler (gcc/clang/cc) found. Install build tools: $(suggest_install_cmd build)"
        fi
        if ! command -v make >/dev/null 2>&1 && ! command -v cmake >/dev/null 2>&1; then
            die "Neither make nor cmake is installed. Install build tools: $(suggest_install_cmd build)"
        fi

        if ! pkg-config --exists dbus-1 2>/dev/null; then
            die "pkg-config or the D-Bus development files are missing. Install build tools: $(suggest_install_cmd build)"
        fi

        local src_dir=""
        if [ -n "${REPO_DIR}" ] && [ -f "${REPO_DIR}/Makefile" ] && [ -f "${REPO_DIR}/src/main.c" ]; then
            src_dir="${TMP_DIR}/source"
            info "Copying local source checkout from ${REPO_DIR}..."
            mkdir -p "${src_dir}"
            cp -R "${REPO_DIR}/src" "${REPO_DIR}/Makefile" "${REPO_DIR}/VERSION" "${src_dir}/"
            if [ -f "${REPO_DIR}/CMakeLists.txt" ]; then
                cp "${REPO_DIR}/CMakeLists.txt" "${src_dir}/"
            fi
            if [ -f "${REPO_DIR}/LICENSE" ]; then
                cp "${REPO_DIR}/LICENSE" "${src_dir}/"
            fi
            if [ -f "${REPO_DIR}/README.md" ]; then
                cp "${REPO_DIR}/README.md" "${src_dir}/"
            fi
            if [ -d "${REPO_DIR}/shell" ]; then
                cp -R "${REPO_DIR}/shell" "${src_dir}/"
            fi
        elif [ -f "./Makefile" ] && [ -f "./src/main.c" ] && [ -f "./VERSION" ]; then
            src_dir="${TMP_DIR}/source"
            info "Copying local source checkout from current directory..."
            mkdir -p "${src_dir}"
            cp -R ./src ./Makefile ./VERSION "${src_dir}/"
            if [ -f "./CMakeLists.txt" ]; then cp ./CMakeLists.txt "${src_dir}/"; fi
            if [ -f "./LICENSE" ]; then cp ./LICENSE "${src_dir}/"; fi
            if [ -f "./README.md" ]; then cp ./README.md "${src_dir}/"; fi
            if [ -d "./shell" ]; then cp -R ./shell "${src_dir}/"; fi
        else
            command -v git >/dev/null 2>&1 || die "git is required to clone TERLG source. Install it: $(suggest_install_cmd build)"
            src_dir="${TMP_DIR}/source"
            local clone_url="${TERLG_GIT_URL:-https://github.com/${REPO}.git}"
            info "Cloning ${clone_url}..."
            if [ -n "${REQUESTED_VERSION}" ]; then
                local tag
                tag="$(normalize_version_tag "${REQUESTED_VERSION}")"
                git clone --depth 1 --branch "${tag}" -- "${clone_url}" "${src_dir}"
            else
                git clone --depth 1 -- "${clone_url}" "${src_dir}"
            fi
        fi

        local src_version="source"
        if [ -f "${src_dir}/VERSION" ]; then
            src_version="$(tr -d ' \t\r\n' < "${src_dir}/VERSION")"
        fi

        local jobs=1
        if command -v nproc >/dev/null 2>&1; then
            jobs="$(nproc)"
        fi

        local built_bin=""
        if command -v cmake >/dev/null 2>&1 && [ -f "${src_dir}/CMakeLists.txt" ]; then
            info "Building with CMake (${jobs} job(s))..."
            cmake -S "${src_dir}" -B "${src_dir}/build-cmake" -DCMAKE_BUILD_TYPE=Release -DTERLG_BUILD_TESTS=OFF
            cmake --build "${src_dir}/build-cmake" --parallel "${jobs}"
            built_bin="${src_dir}/build-cmake/terlg"
        else
            info "Building with Make (${jobs} job(s))..."
            make -C "${src_dir}" -j "${jobs}" CFLAGS="-O2" all
            built_bin="${src_dir}/build/terlg"
        fi

        local bash_comp="" fish_comp=""
        if [ -f "${src_dir}/shell/completions/terlg.bash" ]; then
            bash_comp="${src_dir}/shell/completions/terlg.bash"
        fi
        if [ -f "${src_dir}/shell/completions/terlg.fish" ]; then
            fish_comp="${src_dir}/shell/completions/terlg.fish"
        fi

        install_staged_artifacts "${built_bin}" "${bash_comp}" "${fish_comp}" "${src_version}" "source"
    }

    # -------------------------------------------------------------------------
    # Precompiled binary release installation
    # -------------------------------------------------------------------------
    TMP_DIR="$(mktemp -d "${TMPDIR:-/tmp}/terlg-install.XXXXXX")"
    chmod 700 "${TMP_DIR}"

    if [ "${FROM_SOURCE}" -eq 1 ]; then
        install_from_source
        exit 0
    fi

    # Validate supported precompiled binary architectures
    if [ "${ARCH}" != "x86_64" ] && [ "${ARCH}" != "aarch64" ]; then
        warn "No precompiled TERLG binary is published for architecture '${RAW_ARCH}'."
        if [ "${ALLOW_SOURCE_FALLBACK}" -eq 1 ]; then
            info "Falling back to source build (--allow-source-fallback)."
            install_from_source
            exit 0
        fi
        err "Supported precompiled architectures: x86_64, aarch64."
        info "Source-build fallback: re-run with '--from-source' (requires C17 compiler and make/cmake)."
        info "  Example: ./install.sh --from-source"
        exit 1
    fi

    command -v tar >/dev/null 2>&1 || die "tar is required to extract release archives."
    select_downloader
    info "Using downloader: ${DOWNLOADER}"

    local TAG=""
    if ! TAG="$(resolve_release_tag)"; then
        warn "Could not resolve a published GitHub release for ${REPO}."
        if [ "${ALLOW_SOURCE_FALLBACK}" -eq 1 ]; then
            info "Falling back to source build (--allow-source-fallback)."
            install_from_source
            exit 0
        fi
        die "No compatible release metadata could be retrieved. Check your network connection, specify --version vX.Y.Z, or build from source with --from-source."
    fi

    local TARGET_VER="${TAG#v}"
    info "Target release: ${TAG}"

    local CURRENT_VER=""
    if CURRENT_VER="$(installed_version)"; then
        info "Currently installed version: ${CURRENT_VER}"
        if [ "${CURRENT_VER}" = "${TARGET_VER}" ] && [ "${REINSTALL}" -eq 0 ]; then
            ok "TERLG ${CURRENT_VER} is already installed at ${BIN_DIR}/terlg. Use --reinstall to force reinstallation."
            check_path_guidance
            exit 0
        fi
    elif [ "${MODE}" = "update" ]; then
        info "TERLG is not currently installed at ${BIN_DIR}/terlg; performing fresh installation of ${TAG}."
    fi

    local ASSET_NAME="terlg-linux-${ARCH}.tar.gz"
    local RELEASE_BASE="${TERLG_RELEASE_BASE_URL:-https://github.com/${REPO}/releases/download/${TAG}}"
    RELEASE_BASE="${RELEASE_BASE%/}"
    local ARCHIVE_URL="${RELEASE_BASE}/${ASSET_NAME}"
    local CHECKSUMS_URL="${RELEASE_BASE}/SHA256SUMS"

    local ARCHIVE_PATH="${TMP_DIR}/${ASSET_NAME}"
    local CHECKSUMS_PATH="${TMP_DIR}/SHA256SUMS"

    info "Downloading ${ASSET_NAME}..."
    if ! download_file "${ARCHIVE_URL}" "${ARCHIVE_PATH}"; then
        warn "Failed to download release archive: ${ARCHIVE_URL}"
        if [ "${ALLOW_SOURCE_FALLBACK}" -eq 1 ]; then
            info "Falling back to source build (--allow-source-fallback)."
            install_from_source
            exit 0
        fi
        die "Could not download ${ASSET_NAME} for release ${TAG}. Verify the release exists or use --from-source."
    fi

    info "Downloading SHA256SUMS..."
    if ! download_file "${CHECKSUMS_URL}" "${CHECKSUMS_PATH}"; then
        die "Could not download SHA256SUMS from ${CHECKSUMS_URL}. Refusing to install an unverified archive."
    fi

    [ -s "${ARCHIVE_PATH}" ] || die "Downloaded archive ${ASSET_NAME} is empty."
    [ -s "${CHECKSUMS_PATH}" ] || die "Downloaded SHA256SUMS file is empty."

    # Strictly parse expected checksum for exact asset filename
    local EXPECTED_HASH=""
    local sum_line sum_hash sum_file
    while IFS= read -r sum_line || [ -n "${sum_line}" ]; do
        sum_line="${sum_line%$'\r'}"
        [ -n "${sum_line}" ] || continue
        sum_hash="$(printf '%s\n' "${sum_line}" | awk '{print $1}')"
        sum_file="$(printf '%s\n' "${sum_line}" | awk '{print $2}')"
        sum_file="${sum_file#\*}"
        sum_file="${sum_file#./}"
        if [ "${sum_file}" = "${ASSET_NAME}" ]; then
            EXPECTED_HASH="${sum_hash}"
            break
        fi
    done < "${CHECKSUMS_PATH}"

    if [ -z "${EXPECTED_HASH}" ]; then
        die "SHA256SUMS does not contain an entry for ${ASSET_NAME}. Refusing to install."
    fi
    if [[ ! "${EXPECTED_HASH}" =~ ^[0-9a-fA-F]{64}$ ]]; then
        die "Malformed SHA-256 digest in SHA256SUMS for ${ASSET_NAME}. Refusing to install."
    fi

    local ACTUAL_HASH
    ACTUAL_HASH="$(compute_sha256 "${ARCHIVE_PATH}")"
    if [ "${ACTUAL_HASH,,}" != "${EXPECTED_HASH,,}" ]; then
        err "SHA-256 checksum mismatch for ${ASSET_NAME}!"
        err "  Expected: ${EXPECTED_HASH,,}"
        err "  Actual:   ${ACTUAL_HASH,,}"
        die "Archive integrity check failed. Aborting without extracting or executing downloaded files."
    fi
    ok "SHA-256 checksum verified (${ACTUAL_HASH,,})"

    # Inspect archive listing before extraction to prevent path traversal or corrupted archives
    local tar_listing=""
    if ! tar_listing="$(tar -tzf "${ARCHIVE_PATH}" 2>/dev/null)"; then
        die "Release archive ${ASSET_NAME} is corrupted or not a valid gzipped tar archive."
    fi
    local entry
    while IFS= read -r entry; do
        [ -n "${entry}" ] || continue
        case "${entry}" in
            /*)
                die "Archive contains unsafe absolute path: ${entry}"
                ;;
            ..|../*|*/..|*/../*)
                die "Archive contains unsafe path traversal entry: ${entry}"
                ;;
        esac
    done <<< "${tar_listing}"

    local EXTRACT_DIR="${TMP_DIR}/extract"
    mkdir -p "${EXTRACT_DIR}"
    tar -xzf "${ARCHIVE_PATH}" -C "${EXTRACT_DIR}"

    local STAGED_BIN=""
    if [ -f "${EXTRACT_DIR}/terlg" ] && [ ! -L "${EXTRACT_DIR}/terlg" ]; then
        STAGED_BIN="${EXTRACT_DIR}/terlg"
    elif [ -f "${EXTRACT_DIR}/bin/terlg" ] && [ ! -L "${EXTRACT_DIR}/bin/terlg" ]; then
        STAGED_BIN="${EXTRACT_DIR}/bin/terlg"
    else
        die "Release archive ${ASSET_NAME} does not contain a valid 'terlg' executable."
    fi

    local STAGED_BASH_COMP="" STAGED_FISH_COMP=""
    if [ -f "${EXTRACT_DIR}/completions/terlg.bash" ] && [ ! -L "${EXTRACT_DIR}/completions/terlg.bash" ]; then
        STAGED_BASH_COMP="${EXTRACT_DIR}/completions/terlg.bash"
    fi
    if [ -f "${EXTRACT_DIR}/completions/terlg.fish" ] && [ ! -L "${EXTRACT_DIR}/completions/terlg.fish" ]; then
        STAGED_FISH_COMP="${EXTRACT_DIR}/completions/terlg.fish"
    fi

    install_staged_artifacts "${STAGED_BIN}" "${STAGED_BASH_COMP}" "${STAGED_FISH_COMP}" "${TARGET_VER}" "release:${TAG}"
}

main "$@"
