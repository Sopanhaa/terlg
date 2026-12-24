#!/usr/bin/env bash
set -euo pipefail
IFS=$'\n\t'

SCRIPT_DIR="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -P -- "${SCRIPT_DIR}/../.." && pwd)"

OUT_DIR="${REPO_ROOT}/dist/rpm"
SPEC_ONLY=0
STAGE_DIR=""

cleanup() {
    if [ -n "${STAGE_DIR}" ] && [ -d "${STAGE_DIR}" ]; then
        rm -rf "${STAGE_DIR}"
    fi
}
trap cleanup EXIT HUP INT TERM

usage() {
    cat <<'EOF'
Usage: packaging/fedora/build-rpm.sh [OPTIONS]

Render terlg.spec from VERSION and build an RPM package for Fedora or openSUSE.

Options:
  --out-dir DIR   Output directory for rendered spec and RPMs (default: dist/rpm)
  --spec-only     Generate terlg.spec and source tarball without running rpmbuild
  -h, --help      Show this help message
EOF
}

main() {
    while [ "$#" -gt 0 ]; do
        case "$1" in
            --out-dir)
                shift
                [ "$#" -gt 0 ] || { printf 'Error: --out-dir requires a path.\n' >&2; exit 2; }
                OUT_DIR="$1"
                ;;
            --spec-only) SPEC_ONLY=1 ;;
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

    mkdir -p "${OUT_DIR}/SPECS" "${OUT_DIR}/SOURCES" "${OUT_DIR}/BUILD" "${OUT_DIR}/RPMS" "${OUT_DIR}/SRPMS"
    local spec_file="${OUT_DIR}/SPECS/terlg.spec"
    local source_tar="${OUT_DIR}/SOURCES/terlg-${version}.tar.gz"

    sed "s/@VERSION@/${version}/g" "${SCRIPT_DIR}/terlg.spec.in" > "${spec_file}"

    STAGE_DIR="$(mktemp -d "${TMPDIR:-/tmp}/terlg-rpm-src.XXXXXX")"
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
        -C "${stage}" -czf "${source_tar}" "terlg-${version}"

    printf 'Rendered RPM spec: %s\n' "${spec_file}"
    printf 'Created source tarball: %s\n' "${source_tar}"

    if [ "${SPEC_ONLY}" -eq 1 ]; then
        exit 0
    fi

    if ! command -v rpmbuild >/dev/null 2>&1; then
        printf 'Error: rpmbuild is not installed. Install rpm-build (Fedora/openSUSE) or pass --spec-only.\n' >&2
        exit 1
    fi

    rpmbuild --define "_topdir ${OUT_DIR}" -ba "${spec_file}"
    printf 'RPM build complete under %s/RPMS\n' "${OUT_DIR}"
}

main "$@"
