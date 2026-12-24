#!/usr/bin/env bash
set -euo pipefail
IFS=$'\n\t'

SCRIPT_DIR="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -P -- "${SCRIPT_DIR}/.." && pwd)"
INSTALLER="${REPO_ROOT}/install.sh"

usage() {
    cat <<'EOF'
Usage: scripts/update.sh [OPTIONS]

Upgrade TERLG to the latest stable GitHub release (or a specified version)
with SHA-256 verification and automatic rollback on failure.

Options:
  --version VERSION        Update to a specific version (e.g. v1.1.0 or 1.1.0)
  --reinstall, --force     Reinstall even if the target version is already installed
  --check                  Check whether an update is available without installing
  --system                 Update system-wide installation (/usr/local)
  --prefix DIR             Update installation under custom prefix (default: ~/.local)
  --bin-dir DIR            Override binary directory (default: <prefix>/bin)
  --from-source            Rebuild and update from source
  --no-completions         Skip updating Bash and Fish completions
  --dry-run                Preview update actions without modifying files
  -h, --help               Show this help message
EOF
}

main() {
    local check_only=0
    local system_wide=0
    local prefix=""
    local bin_dir=""
    local requested_version=""
    local pass_args=()

    while [ "$#" -gt 0 ]; do
        case "$1" in
            --check) check_only=1 ;;
            --force) pass_args+=(--reinstall) ;;
            --reinstall) pass_args+=(--reinstall) ;;
            --system)
                system_wide=1
                pass_args+=(--system)
                ;;
            --prefix)
                shift
                [ "$#" -gt 0 ] || { printf '[terlg] ERROR: --prefix requires a path.\n' >&2; exit 2; }
                prefix="$1"
                pass_args+=(--prefix "$1")
                ;;
            --prefix=*)
                prefix="${1#--prefix=}"
                pass_args+=("$1")
                ;;
            --bin-dir)
                shift
                [ "$#" -gt 0 ] || { printf '[terlg] ERROR: --bin-dir requires a path.\n' >&2; exit 2; }
                bin_dir="$1"
                pass_args+=(--bin-dir "$1")
                ;;
            --bin-dir=*)
                bin_dir="${1#--bin-dir=}"
                pass_args+=("$1")
                ;;
            --version)
                shift
                [ "$#" -gt 0 ] || { printf '[terlg] ERROR: --version requires a value.\n' >&2; exit 2; }
                requested_version="$1"
                pass_args+=(--version "$1")
                ;;
            --version=*)
                requested_version="${1#--version=}"
                pass_args+=("$1")
                ;;
            --from-source|--allow-source-fallback|--no-completions|--dry-run|--strict-deps)
                pass_args+=("$1")
                ;;
            -h|--help) usage; exit 0 ;;
            *)
                printf '[terlg] ERROR: unknown option: %s\n' "$1" >&2
                usage >&2
                exit 2
                ;;
        esac
        shift
    done

    if [ "${check_only}" -eq 1 ]; then
        if [ -z "${prefix}" ]; then
            if [ "${system_wide}" -eq 1 ]; then prefix="/usr/local"; else prefix="${HOME}/.local"; fi
        fi
        if [ -z "${bin_dir}" ]; then bin_dir="${prefix%/}/bin"; fi

        local current="not installed"
        if [ -x "${bin_dir}/terlg" ]; then
            local out
            out="$("${bin_dir}/terlg" --version 2>/dev/null || true)"
            case "${out}" in
                "terlg "*) current="${out#terlg }" ;;
            esac
        fi

        local target=""
        if [ -n "${requested_version}" ]; then
            target="${requested_version#v}"
        elif [ -n "${TERLG_LATEST_VERSION:-}" ]; then
            target="${TERLG_LATEST_VERSION#v}"
        else
            local repo="${TERLG_REPO:-Sopanhaa/terlg}"
            local api_url="${TERLG_API_URL:-https://api.github.com/repos/${repo}/releases/latest}"
            local raw=""
            if command -v curl >/dev/null 2>&1; then
                case "${api_url}" in
                    file://*)
                        raw="$(curl -fsSL --proto '=file' -- "${api_url}" 2>/dev/null || true)"
                        ;;
                    https://*)
                        raw="$(curl -fsSL --proto '=https' --tlsv1.2 --connect-timeout 15 --max-time 30 -H "Accept: application/vnd.github+json" -- "${api_url}" 2>/dev/null || true)"
                        ;;
                esac
            elif command -v wget >/dev/null 2>&1; then
                case "${api_url}" in
                    https://*)
                        raw="$(wget -qO- --https-only --timeout=30 --header="Accept: application/vnd.github+json" -- "${api_url}" 2>/dev/null || true)"
                        ;;
                esac
            fi
            target="$(printf '%s\n' "${raw}" | sed -n 's/.*"tag_name"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n 1)"
            target="${target#v}"
        fi

        printf '[terlg] Installed version: %s\n' "${current}"
        if [ -z "${target}" ]; then
            printf '[terlg] Latest version:    unavailable (could not query releases)\n' >&2
            exit 1
        fi
        printf '[terlg] Target version:    %s\n' "${target}"
        if [ "${current}" = "${target}" ]; then
            printf '[terlg] TERLG is up to date.\n'
        else
            printf '[terlg] Update available: %s -> %s\n' "${current}" "${target}"
        fi
        exit 0
    fi

    if [ ! -f "${INSTALLER}" ]; then
        printf '[terlg] ERROR: installer not found at %s\n' "${INSTALLER}" >&2
        exit 1
    fi

    exec bash "${INSTALLER}" --update --repo-dir "${REPO_ROOT}" "${pass_args[@]}"
}

main "$@"
