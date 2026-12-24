#!/usr/bin/env bash
set -euo pipefail
IFS=$'\n\t'

SCRIPT_DIR="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -P -- "${SCRIPT_DIR}/.." && pwd)"

TOOL="make"
BUILD_TYPE="Release"
STATIC_LIBSTDCXX=0
REPRODUCIBLE=0
STRIP_BINARY=0
RUN_TESTS=0
BUILD_DIST=0
CLEAN_FIRST=0
JOBS=""
STAGE_DIR=""

cleanup() {
    if [ -n "${STAGE_DIR}" ] && [ -d "${STAGE_DIR}" ]; then
        rm -rf "${STAGE_DIR}"
    fi
}
trap cleanup EXIT HUP INT TERM

detect_arch() {
    case "$(uname -m)" in
        x86_64|amd64) printf 'x86_64' ;;
        aarch64|arm64) printf 'aarch64' ;;
        *) uname -m ;;
    esac
}

package_dist() {
    local binary_path="$1"
    [ -f "${binary_path}" ] || {
        printf 'Error: built binary not found at %s\n' "${binary_path}" >&2
        exit 1
    }

    local arch
    arch="$(detect_arch)"
    local archive_name="terlg-linux-${arch}.tar.gz"
    local dist_dir="${REPO_ROOT}/dist"

    STAGE_DIR="$(mktemp -d "${TMPDIR:-/tmp}/terlg-dist.XXXXXX")"
    mkdir -p "${STAGE_DIR}/completions" "${dist_dir}"

    install -m 0755 "${binary_path}" "${STAGE_DIR}/terlg"
    install -m 0644 "${REPO_ROOT}/LICENSE" "${STAGE_DIR}/LICENSE"
    install -m 0644 "${REPO_ROOT}/README.md" "${STAGE_DIR}/README.md"
    install -m 0644 "${REPO_ROOT}/VERSION" "${STAGE_DIR}/VERSION"
    if [ -f "${REPO_ROOT}/shell/completions/terlg.bash" ]; then
        install -m 0644 "${REPO_ROOT}/shell/completions/terlg.bash" "${STAGE_DIR}/completions/terlg.bash"
    fi
    if [ -f "${REPO_ROOT}/shell/completions/terlg.fish" ]; then
        install -m 0644 "${REPO_ROOT}/shell/completions/terlg.fish" "${STAGE_DIR}/completions/terlg.fish"
    fi

    local tar_args=(--sort=name --owner=0 --group=0 --numeric-owner)
    if [ -n "${SOURCE_DATE_EPOCH:-}" ]; then
        tar_args+=(--mtime="@${SOURCE_DATE_EPOCH}")
    fi

    tar "${tar_args[@]}" -C "${STAGE_DIR}" -czf "${dist_dir}/${archive_name}" .
    (cd "${dist_dir}" && sha256sum "${archive_name}" > SHA256SUMS)
    printf 'Created %s and %s/SHA256SUMS\n' "${dist_dir}/${archive_name}" "${dist_dir}"
}

usage() {
    cat <<'EOF'
Usage: scripts/build.sh [OPTIONS]

Build TERLG using Make or CMake.

Options:
  --make              Build using Makefile (default)
  --cmake             Build using CMake (into build/cmake)
  --release           Optimized release build (default)
  --debug             Debug build (-O0 -g)
  --static-libstdcxx  Statically link libstdc++ and libgcc for portable Linux binaries
  --reproducible      Enable reproducible build flags (-ffile-prefix-map)
  --strip             Strip debug symbols from the built binary
  --test              Run the automated test suite after building
  --dist              Create release tarball and SHA256SUMS under dist/
  --clean             Remove previous build/ and dist/ directories first
  -j, --jobs N        Parallel build jobs (defaults to nproc)
  -h, --help          Show this help message
EOF
}

detect_jobs() {
    if [ -n "${JOBS}" ]; then
        printf '%s' "${JOBS}"
        return
    fi
    if command -v nproc >/dev/null 2>&1; then
        nproc
    else
        printf '1'
    fi
}

require_cmd() {
    local cmd="$1"
    if ! command -v "${cmd}" >/dev/null 2>&1; then
        printf 'Error: required build tool "%s" is not installed.\n' "${cmd}" >&2
        if [ -x "${SCRIPT_DIR}/check-dependencies.sh" ]; then
            printf 'Run "%s --build" for installation instructions.\n' "${SCRIPT_DIR}/check-dependencies.sh" >&2
        fi
        exit 1
    fi
}

has_cxx_compiler() {
    command -v "${CXX:-}" >/dev/null 2>&1 || command -v c++ >/dev/null 2>&1 || command -v g++ >/dev/null 2>&1 || command -v clang++ >/dev/null 2>&1
}

main() {
    while [ "$#" -gt 0 ]; do
        case "$1" in
            --make) TOOL="make" ;;
            --cmake) TOOL="cmake" ;;
            --release) BUILD_TYPE="Release" ;;
            --debug) BUILD_TYPE="Debug" ;;
            --static-libstdcxx) STATIC_LIBSTDCXX=1 ;;
            --reproducible) REPRODUCIBLE=1 ;;
            --strip) STRIP_BINARY=1 ;;
            --test) RUN_TESTS=1 ;;
            --dist) BUILD_DIST=1 ;;
            --clean) CLEAN_FIRST=1 ;;
            -j|--jobs)
                shift
                if [ "$#" -eq 0 ]; then
                    printf 'Error: --jobs requires a numeric argument.\n' >&2
                    exit 2
                fi
                JOBS="$1"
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

    if ! has_cxx_compiler; then
        printf 'Error: no C++17 compiler found (c++, g++, or clang++).\n' >&2
        if [ -x "${SCRIPT_DIR}/check-dependencies.sh" ]; then
            printf 'Hint: %s\n' "$("${SCRIPT_DIR}/check-dependencies.sh" --build --install-cmd)" >&2
        fi
        exit 1
    fi

    local jobs
    jobs="$(detect_jobs)"

    if [ "${CLEAN_FIRST}" -eq 1 ]; then
        rm -rf "${REPO_ROOT}/build" "${REPO_ROOT}/dist"
    fi

    if [ "${TOOL}" = "cmake" ]; then
        require_cmd cmake
        local build_dir="${REPO_ROOT}/build/cmake"
        local cmake_args=(
            -S "${REPO_ROOT}"
            -B "${build_dir}"
            -DCMAKE_BUILD_TYPE="${BUILD_TYPE}"
            -DTERLG_BUILD_TESTS=ON
        )
        if [ "${STATIC_LIBSTDCXX}" -eq 1 ]; then
            cmake_args+=(-DTERLG_STATIC_LIBSTDCXX=ON)
        fi
        if [ "${REPRODUCIBLE}" -eq 1 ]; then
            cmake_args+=(-DTERLG_REPRODUCIBLE_BUILD=ON)
        fi
        cmake "${cmake_args[@]}"
        cmake --build "${build_dir}" --parallel "${jobs}"
        if [ "${STRIP_BINARY}" -eq 1 ] && command -v strip >/dev/null 2>&1; then
            strip "${build_dir}/terlg"
        fi
        if [ "${RUN_TESTS}" -eq 1 ]; then
            ctest --test-dir "${build_dir}" --output-on-failure
        fi
        if [ "${BUILD_DIST}" -eq 1 ]; then
            package_dist "${build_dir}/terlg"
        fi
    else
        require_cmd make
        local make_args=(
            -C "${REPO_ROOT}"
            -j "${jobs}"
            "STATIC_LIBSTDCXX=${STATIC_LIBSTDCXX}"
            "REPRODUCIBLE=${REPRODUCIBLE}"
            "STRIP_BINARY=${STRIP_BINARY}"
        )
        if [ "${BUILD_TYPE}" = "Debug" ]; then
            make_args+=("CXXFLAGS=-O0 -g")
        else
            make_args+=("CXXFLAGS=-O2")
        fi
        make "${make_args[@]}" all
        if [ "${RUN_TESTS}" -eq 1 ]; then
            make "${make_args[@]}" test
        fi
        if [ "${BUILD_DIST}" -eq 1 ]; then
            package_dist "${REPO_ROOT}/build/terlg"
        fi
    fi

    printf 'Build complete.\n'
}

main "$@"
