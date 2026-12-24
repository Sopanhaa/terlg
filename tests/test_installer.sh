#!/usr/bin/env bash
# End-to-end automated test suite for TERLG universal installer, updater,
# uninstaller, dependency checker, completions, and packaging scripts.
set -euo pipefail
IFS=$'\n\t'

SCRIPT_DIR="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -P -- "${SCRIPT_DIR}/.." && pwd)"

WORK_DIR="$(mktemp -d "${TMPDIR:-/tmp}/terlg-installer-tests.XXXXXX")"
cleanup() {
    if [ -n "${WORK_DIR}" ] && [ -d "${WORK_DIR}" ]; then
        rm -rf "${WORK_DIR}"
    fi
}
trap cleanup EXIT HUP INT TERM

PASS_COUNT=0
pass() {
    PASS_COUNT=$((PASS_COUNT + 1))
    printf '  [PASS] %s\n' "$*"
}
fail() {
    printf '  [FAIL] %s\n' "$*" >&2
    exit 1
}

assert_file_exists() {
    [ -e "$1" ] || fail "Expected path to exist: $1"
}
assert_file_missing() {
    [ ! -e "$1" ] && [ ! -L "$1" ] || fail "Expected path NOT to exist: $1"
}
assert_contains() {
    local file="$1"
    local needle="$2"
    if ! grep -Fq -- "${needle}" "${file}"; then
        printf -- '--- Output from %s ---\n' "${file}" >&2
        cat "${file}" >&2
        fail "Expected output to contain: ${needle}"
    fi
}

# Helper: create a realistic release asset archive + SHA256SUMS for a given version & arch
make_release_dir() {
    local dir="$1"
    local ver="$2"
    local arch="$3"
    local broken_bin="${4:-0}"
    local stage="${WORK_DIR}/stage-${ver}-${arch}-${broken_bin}"
    rm -rf "${stage}" "${dir}"
    mkdir -p "${stage}/completions" "${dir}"

    if [ "${broken_bin}" -eq 1 ]; then
        cat > "${stage}/terlg" <<'EOF'
#!/usr/bin/env bash
exit 42
EOF
    elif [ -x "${REPO_ROOT}/build/terlg" ] && [ -f "${REPO_ROOT}/VERSION" ] && [ "${ver}" = "$(tr -d ' \t\r\n' < "${REPO_ROOT}/VERSION")" ]; then
        cp "${REPO_ROOT}/build/terlg" "${stage}/terlg"
    else
        cat > "${stage}/terlg" <<EOF
#!/usr/bin/env bash
if [ "\${1:-}" = "--version" ] || [ "\${1:-}" = "-V" ]; then
    printf 'terlg %s\n' '${ver}'
    exit 0
fi
if [ "\${1:-}" = "--help" ] || [ "\${1:-}" = "-h" ]; then
    printf 'Usage: terlg [--player NAME]\n'
    exit 0
fi
exit 0
EOF
    fi
    chmod 0755 "${stage}/terlg"
    cp "${REPO_ROOT}/LICENSE" "${stage}/LICENSE"
    cp "${REPO_ROOT}/README.md" "${stage}/README.md"
    printf '%s\n' "${ver}" > "${stage}/VERSION"
    cp "${REPO_ROOT}/shell/completions/terlg.bash" "${stage}/completions/terlg.bash"
    cp "${REPO_ROOT}/shell/completions/terlg.fish" "${stage}/completions/terlg.fish"

    local archive="terlg-linux-${arch}.tar.gz"
    tar -C "${stage}" -czf "${dir}/${archive}" .
    (cd "${dir}" && sha256sum "${archive}" > SHA256SUMS)
}

printf 'Running TERLG installer & distribution test suite...\n'

# Create mock runtime dependencies bin dir so tests are deterministic regardless of host playerctl
MOCK_DEPS="${WORK_DIR}/mock-deps"
mkdir -p "${MOCK_DEPS}"
cat > "${MOCK_DEPS}/playerctl" <<'EOF'
#!/usr/bin/env bash
if [ "${1:-}" = "--version" ]; then printf 'v2.4.1\n'; fi
EOF
chmod 0755 "${MOCK_DEPS}/playerctl"
TEST_PATH="${MOCK_DEPS}:${PATH}"

ARCH_NOW="$(uname -m)"
case "${ARCH_NOW}" in
    x86_64|amd64) NORM_ARCH="x86_64" ;;
    aarch64|arm64) NORM_ARCH="aarch64" ;;
    *) NORM_ARCH="x86_64" ;;
esac

# ---------------------------------------------------------------------------
# 1. Fresh user-local installation via curl (file:// release fixture) + PATH notice
# ---------------------------------------------------------------------------
REL_V1="${WORK_DIR}/rel-1.0.0"
make_release_dir "${REL_V1}" "1.0.0" "${NORM_ARCH}"
PREFIX1="${WORK_DIR}/prefix-1"
HOME1="${WORK_DIR}/home-1"
mkdir -p "${HOME1}"

PATH="${TEST_PATH}" \
HOME="${HOME1}" \
SHELL="/bin/bash" \
TERLG_DOWNLOADER="curl" \
TERLG_RELEASE_BASE_URL="file://${REL_V1}" \
TERLG_LATEST_VERSION="v1.0.0" \
bash "${REPO_ROOT}/install.sh" --prefix "${PREFIX1}" > "${WORK_DIR}/t1.log" 2>&1

assert_file_exists "${PREFIX1}/bin/terlg"
assert_file_exists "${PREFIX1}/share/bash-completion/completions/terlg"
assert_file_exists "${PREFIX1}/share/fish/vendor_completions.d/terlg.fish"
assert_file_exists "${PREFIX1}/share/terlg/install-manifest.txt"
assert_contains "${WORK_DIR}/t1.log" "SHA-256 checksum verified"
assert_contains "${WORK_DIR}/t1.log" "not currently in your PATH"
[ "$("${PREFIX1}/bin/terlg" --version)" = "terlg 1.0.0" ] || fail "Installed binary version mismatch"
pass "Fresh installation with SHA-256 verification, completions, manifest, and PATH guidance"

# ---------------------------------------------------------------------------
# 2. Idempotent reinstall check (already installed skips unless --reinstall)
# ---------------------------------------------------------------------------
PATH="${TEST_PATH}" \
TERLG_DOWNLOADER="curl" \
TERLG_RELEASE_BASE_URL="file://${REL_V1}" \
TERLG_LATEST_VERSION="v1.0.0" \
bash "${REPO_ROOT}/install.sh" --prefix "${PREFIX1}" > "${WORK_DIR}/t2_skip.log" 2>&1
assert_contains "${WORK_DIR}/t2_skip.log" "already installed"

PATH="${TEST_PATH}" \
TERLG_DOWNLOADER="curl" \
TERLG_RELEASE_BASE_URL="file://${REL_V1}" \
TERLG_LATEST_VERSION="v1.0.0" \
bash "${REPO_ROOT}/install.sh" --prefix "${PREFIX1}" --reinstall > "${WORK_DIR}/t2_reinstall.log" 2>&1
assert_contains "${WORK_DIR}/t2_reinstall.log" "Installed terlg 1.0.0"
pass "Idempotent skip when up to date + forced --reinstall"

# ---------------------------------------------------------------------------
# 3. Piped curl/wget style execution (cat install.sh | bash -s -- ...)
# ---------------------------------------------------------------------------
PREFIX_PIPE="${WORK_DIR}/prefix-pipe"
PATH="${TEST_PATH}" \
TERLG_DOWNLOADER="curl" \
TERLG_RELEASE_BASE_URL="file://${REL_V1}" \
TERLG_LATEST_VERSION="v1.0.0" \
bash -s -- --prefix "${PREFIX_PIPE}" < "${REPO_ROOT}/install.sh" > "${WORK_DIR}/t3_pipe.log" 2>&1
[ "$("${PREFIX_PIPE}/bin/terlg" --version)" = "terlg 1.0.0" ] || fail "Piped install failed"
pass "Piped execution (curl/wget | bash -s -- ...)"

# ---------------------------------------------------------------------------
# 4. Simulated wget downloader path (mock HTTPS server via mock wget)
# ---------------------------------------------------------------------------
MOCK_WGET_DIR="${WORK_DIR}/mock-wget"
mkdir -p "${MOCK_WGET_DIR}"
cat > "${MOCK_WGET_DIR}/wget" <<EOF
#!/usr/bin/env bash
out=""
url=""
prev=""
for arg in "\$@"; do
    if [ "\${prev}" = "-O" ]; then out="\$arg"; prev=""; continue; fi
    case "\$arg" in
        -O) prev="-O" ;;
        -qO-|-O-) out="-" ;;
        -O*) out="\${arg#-O}" ;;
        https://*) url="\$arg" ;;
    esac
done
file="\$(basename -- "\$url")"
if [ "\$out" = "-" ]; then
    printf '{"tag_name": "v1.0.0"}\n'
elif [ -f "${REL_V1}/\$file" ]; then
    cp "${REL_V1}/\$file" "\$out"
else
    exit 8
fi
EOF
chmod 0755 "${MOCK_WGET_DIR}/wget"
PREFIX_WGET="${WORK_DIR}/prefix-wget"
if ! PATH="${MOCK_WGET_DIR}:${TEST_PATH}" \
    TERLG_DOWNLOADER="wget" \
    bash "${REPO_ROOT}/install.sh" --prefix "${PREFIX_WGET}" > "${WORK_DIR}/t4_wget.log" 2>&1; then
    cat "${WORK_DIR}/t4_wget.log" >&2
    fail "wget install failed"
fi
assert_contains "${WORK_DIR}/t4_wget.log" "Using downloader: wget"
[ "$("${PREFIX_WGET}/bin/terlg" --version)" = "terlg 1.0.0" ] || fail "wget install failed"
pass "wget downloader path with GitHub API JSON tag resolution"

# ---------------------------------------------------------------------------
# 5. Upgrade (1.0.0 -> 1.1.0) via scripts/update.sh + --check
# ---------------------------------------------------------------------------
REL_V2="${WORK_DIR}/rel-1.1.0"
make_release_dir "${REL_V2}" "1.1.0" "${NORM_ARCH}"

PATH="${TEST_PATH}" \
TERLG_LATEST_VERSION="v1.1.0" \
bash "${REPO_ROOT}/scripts/update.sh" --check --prefix "${PREFIX1}" > "${WORK_DIR}/t5_check.log" 2>&1
assert_contains "${WORK_DIR}/t5_check.log" "Update available: 1.0.0 -> 1.1.0"

PATH="${TEST_PATH}" \
TERLG_DOWNLOADER="curl" \
TERLG_RELEASE_BASE_URL="file://${REL_V2}" \
TERLG_LATEST_VERSION="v1.1.0" \
bash "${REPO_ROOT}/scripts/update.sh" --prefix "${PREFIX1}" > "${WORK_DIR}/t5_update.log" 2>&1
[ "$("${PREFIX1}/bin/terlg" --version)" = "terlg 1.1.0" ] || fail "Upgrade to 1.1.0 failed"
pass "Update check and upgrade 1.0.0 -> 1.1.0"

# ---------------------------------------------------------------------------
# 6. Rollback when new binary fails post-install verification
# ---------------------------------------------------------------------------
REL_BROKEN="${WORK_DIR}/rel-1.2.0-broken"
make_release_dir "${REL_BROKEN}" "1.2.0" "${NORM_ARCH}" 1
if PATH="${TEST_PATH}" \
    TERLG_DOWNLOADER="curl" \
    TERLG_RELEASE_BASE_URL="file://${REL_BROKEN}" \
    TERLG_LATEST_VERSION="v1.2.0" \
    bash "${REPO_ROOT}/scripts/update.sh" --prefix "${PREFIX1}" > "${WORK_DIR}/t6_rollback.log" 2>&1; then
    fail "Broken binary upgrade should have failed and rolled back"
fi
assert_contains "${WORK_DIR}/t6_rollback.log" "Restored previous TERLG installation"
[ "$("${PREFIX1}/bin/terlg" --version)" = "terlg 1.1.0" ] || fail "Rollback did not restore 1.1.0"
pass "Automatic rollback on broken binary verification failure"

# ---------------------------------------------------------------------------
# 7. Safe uninstall (removes only TERLG-owned files; preserves unrelated files & user config)
# ---------------------------------------------------------------------------
printf 'user-owned-file\n' > "${PREFIX1}/bin/other-tool"
mkdir -p "${HOME1}/.config/terlg"
printf 'keep-config=true\n' > "${HOME1}/.config/terlg/config"

# Dry run first must NOT remove anything
HOME="${HOME1}" bash "${REPO_ROOT}/scripts/uninstall.sh" --prefix "${PREFIX1}" --dry-run > "${WORK_DIR}/t7_dry.log" 2>&1
assert_file_exists "${PREFIX1}/bin/terlg"

HOME="${HOME1}" bash "${REPO_ROOT}/scripts/uninstall.sh" --prefix "${PREFIX1}" > "${WORK_DIR}/t7_uninstall.log" 2>&1
assert_file_missing "${PREFIX1}/bin/terlg"
assert_file_missing "${PREFIX1}/share/bash-completion/completions/terlg"
assert_file_missing "${PREFIX1}/share/fish/vendor_completions.d/terlg.fish"
assert_file_missing "${PREFIX1}/share/terlg/install-manifest.txt"
assert_file_missing "${PREFIX1}/share/terlg"
assert_file_exists "${PREFIX1}/bin/other-tool"
assert_file_exists "${HOME1}/.config/terlg/config"
pass "Safe dry-run and uninstall (removes only TERLG files; keeps unrelated tools and user config)"

# ---------------------------------------------------------------------------
# 8. Checksum mismatch rejection (never extracts or installs tampered archive)
# ---------------------------------------------------------------------------
REL_BADSUM="${WORK_DIR}/rel-badsum"
make_release_dir "${REL_BADSUM}" "1.0.0" "${NORM_ARCH}"
printf '0000000000000000000000000000000000000000000000000000000000000000  terlg-linux-%s.tar.gz\n' "${NORM_ARCH}" > "${REL_BADSUM}/SHA256SUMS"
PREFIX_BADSUM="${WORK_DIR}/prefix-badsum"
if PATH="${TEST_PATH}" \
    TERLG_DOWNLOADER="curl" \
    TERLG_RELEASE_BASE_URL="file://${REL_BADSUM}" \
    TERLG_LATEST_VERSION="v1.0.0" \
    bash "${REPO_ROOT}/install.sh" --prefix "${PREFIX_BADSUM}" > "${WORK_DIR}/t8_badsum.log" 2>&1; then
    fail "Checksum mismatch should have aborted installation"
fi
assert_contains "${WORK_DIR}/t8_badsum.log" "SHA-256 checksum mismatch"
assert_file_missing "${PREFIX_BADSUM}/bin/terlg"
pass "SHA-256 checksum mismatch aborts without extracting or installing"

# ---------------------------------------------------------------------------
# 9. Missing SHA256SUMS / failed download rejection
# ---------------------------------------------------------------------------
REL_NOSUM="${WORK_DIR}/rel-nosum"
make_release_dir "${REL_NOSUM}" "1.0.0" "${NORM_ARCH}"
rm -f "${REL_NOSUM}/SHA256SUMS"
PREFIX_NOSUM="${WORK_DIR}/prefix-nosum"
if PATH="${TEST_PATH}" \
    TERLG_DOWNLOADER="curl" \
    TERLG_RELEASE_BASE_URL="file://${REL_NOSUM}" \
    TERLG_LATEST_VERSION="v1.0.0" \
    bash "${REPO_ROOT}/install.sh" --prefix "${PREFIX_NOSUM}" > "${WORK_DIR}/t9_nosum.log" 2>&1; then
    fail "Missing SHA256SUMS should have aborted installation"
fi
assert_contains "${WORK_DIR}/t9_nosum.log" "Refusing to install an unverified archive"
assert_file_missing "${PREFIX_NOSUM}/bin/terlg"

if PATH="${TEST_PATH}" \
    TERLG_DOWNLOADER="curl" \
    TERLG_RELEASE_BASE_URL="file://${WORK_DIR}/does-not-exist" \
    TERLG_LATEST_VERSION="v1.0.0" \
    bash "${REPO_ROOT}/install.sh" --prefix "${PREFIX_NOSUM}" > "${WORK_DIR}/t9_nodl.log" 2>&1; then
    fail "Failed archive download should have aborted installation"
fi
assert_contains "${WORK_DIR}/t9_nodl.log" "Failed to download release archive"
pass "Missing SHA256SUMS and failed download rejections"

# ---------------------------------------------------------------------------
# 10. Path-traversal and corrupted archive rejection (even if checksum matches!)
# ---------------------------------------------------------------------------
REL_TRAVERSAL="${WORK_DIR}/rel-traversal"
mkdir -p "${REL_TRAVERSAL}"
TRAV_STAGE="${WORK_DIR}/trav-stage/nested"
mkdir -p "${TRAV_STAGE}"
printf 'evil\n' > "${WORK_DIR}/trav-stage/escape.txt"
tar -P -C "${TRAV_STAGE}" -czf "${REL_TRAVERSAL}/terlg-linux-${NORM_ARCH}.tar.gz" ../escape.txt
(cd "${REL_TRAVERSAL}" && sha256sum "terlg-linux-${NORM_ARCH}.tar.gz" > SHA256SUMS)
PREFIX_TRAV="${WORK_DIR}/prefix-trav"
if PATH="${TEST_PATH}" \
    TERLG_DOWNLOADER="curl" \
    TERLG_RELEASE_BASE_URL="file://${REL_TRAVERSAL}" \
    TERLG_LATEST_VERSION="v1.0.0" \
    bash "${REPO_ROOT}/install.sh" --prefix "${PREFIX_TRAV}" > "${WORK_DIR}/t10_trav.log" 2>&1; then
    fail "Path traversal archive should have been rejected"
fi
assert_contains "${WORK_DIR}/t10_trav.log" "unsafe path traversal"

REL_CORRUPT="${WORK_DIR}/rel-corrupt"
mkdir -p "${REL_CORRUPT}"
printf 'not-a-valid-tar-gz-file\n' > "${REL_CORRUPT}/terlg-linux-${NORM_ARCH}.tar.gz"
(cd "${REL_CORRUPT}" && sha256sum "terlg-linux-${NORM_ARCH}.tar.gz" > SHA256SUMS)
if PATH="${TEST_PATH}" \
    TERLG_DOWNLOADER="curl" \
    TERLG_RELEASE_BASE_URL="file://${REL_CORRUPT}" \
    TERLG_LATEST_VERSION="v1.0.0" \
    bash "${REPO_ROOT}/install.sh" --prefix "${PREFIX_TRAV}" > "${WORK_DIR}/t10_corrupt.log" 2>&1; then
    fail "Corrupted archive should have been rejected"
fi
assert_contains "${WORK_DIR}/t10_corrupt.log" "corrupted or not a valid gzipped tar archive"
pass "Path-traversal and corrupted archives blocked before extraction"

# ---------------------------------------------------------------------------
# 11. Unsupported architecture & non-Linux rejection
# ---------------------------------------------------------------------------
if PATH="${TEST_PATH}" \
    TERLG_ARCH_OVERRIDE="riscv64" \
    bash "${REPO_ROOT}/install.sh" --prefix "${WORK_DIR}/prefix-arch" > "${WORK_DIR}/t11_arch.log" 2>&1; then
    fail "Unsupported architecture without source fallback should fail clearly"
fi
assert_contains "${WORK_DIR}/t11_arch.log" "No precompiled TERLG binary is published for architecture 'riscv64'"
assert_contains "${WORK_DIR}/t11_arch.log" "--from-source"

if PATH="${TEST_PATH}" \
    TERLG_OS_OVERRIDE="Darwin" \
    bash "${REPO_ROOT}/install.sh" --prefix "${WORK_DIR}/prefix-os" > "${WORK_DIR}/t11_os.log" 2>&1; then
    fail "Non-Linux OS should be rejected"
fi
assert_contains "${WORK_DIR}/t11_os.log" "TERLG supports Linux only"
pass "Unsupported architecture and non-Linux OS handling"

# ---------------------------------------------------------------------------
# 12. Missing dependencies detection (--strict-deps and check-dependencies.sh)
# ---------------------------------------------------------------------------
MINIMAL_BIN="${WORK_DIR}/minimal-bin"
mkdir -p "${MINIMAL_BIN}"
for tool in bash sh uname dirname basename awk sed grep tr rm mkdir mktemp chmod id cat cp mv tar sha256sum curl; do
    if command -v "${tool}" >/dev/null 2>&1; then
        ln -sf "$(command -v "${tool}")" "${MINIMAL_BIN}/${tool}"
    fi
done
if PATH="${MINIMAL_BIN}" bash "${REPO_ROOT}/install.sh" --prefix "${WORK_DIR}/prefix-deps" --strict-deps > "${WORK_DIR}/t12_deps.log" 2>&1; then
    fail "--strict-deps should fail when playerctl is missing"
fi
assert_contains "${WORK_DIR}/t12_deps.log" "Missing runtime dependencies required to run terlg: playerctl"

if PATH="${MINIMAL_BIN}" bash "${REPO_ROOT}/scripts/check-dependencies.sh" --runtime > "${WORK_DIR}/t12_chk.log" 2>&1; then
    fail "check-dependencies.sh --runtime should fail when playerctl is missing"
fi
assert_contains "${WORK_DIR}/t12_chk.log" "[MISSING]  playerctl"
pass "Missing dependency detection in installer and check-dependencies.sh"

# ---------------------------------------------------------------------------
# 13. Shell completions syntax + loading (Bash & Fish)
# ---------------------------------------------------------------------------
bash -n "${REPO_ROOT}/shell/completions/terlg.bash"
bash -c "source '${REPO_ROOT}/shell/completions/terlg.bash'; declare -F _terlg_completions >/dev/null"
if command -v fish >/dev/null 2>&1; then
    FISH_HOME="${WORK_DIR}/fish-home"
    mkdir -p "${FISH_HOME}"
    fish -n "${REPO_ROOT}/shell/completions/terlg.fish"
    HOME="${FISH_HOME}" fish -c "source '${REPO_ROOT}/shell/completions/terlg.fish'; functions -q __terlg_list_players"
fi
pass "Bash and Fish shell completions syntax and loading"

# ---------------------------------------------------------------------------
# 14. Packaging scripts verification (DEB, RPM spec, Arch PKGBUILD)
# ---------------------------------------------------------------------------
if [ -f "${REPO_ROOT}/VERSION" ] && [ -f "${REPO_ROOT}/packaging/debian/build-deb.sh" ]; then
    PKG_OUT="${WORK_DIR}/pkg-out"
    mkdir -p "${PKG_OUT}"
    if command -v dpkg-deb >/dev/null 2>&1; then
        DEB_BIN="${WORK_DIR}/mock-deb-bin"
        if [ -x "${REPO_ROOT}/build/terlg" ]; then
            DEB_BIN="${REPO_ROOT}/build/terlg"
        else
            printf '#!/usr/bin/env bash\nprintf "terlg 1.0.0\\n"\n' > "${DEB_BIN}"
            chmod 0755 "${DEB_BIN}"
        fi
        bash "${REPO_ROOT}/packaging/debian/build-deb.sh" --binary "${DEB_BIN}" --out-dir "${PKG_OUT}/deb" > "${WORK_DIR}/t14_deb.log" 2>&1
        deb_matches=("${PKG_OUT}/deb"/terlg_*.deb)
        DEB_FILE="${deb_matches[0]}"
        dpkg-deb --info "${DEB_FILE}" > "${WORK_DIR}/t14_deb_info.log"
        dpkg-deb --contents "${DEB_FILE}" > "${WORK_DIR}/t14_deb_contents.log"
        assert_contains "${WORK_DIR}/t14_deb_info.log" "Package: terlg"
        assert_contains "${WORK_DIR}/t14_deb_info.log" "Depends: libc6 (>= 2.35), playerctl, curl"
        assert_contains "${WORK_DIR}/t14_deb_contents.log" "./usr/bin/terlg"
        assert_contains "${WORK_DIR}/t14_deb_contents.log" "./usr/share/bash-completion/completions/terlg"
        assert_contains "${WORK_DIR}/t14_deb_contents.log" "./usr/share/fish/vendor_completions.d/terlg.fish"
        assert_contains "${WORK_DIR}/t14_deb_contents.log" "./usr/share/doc/terlg/changelog.Debian.gz"
        assert_contains "${WORK_DIR}/t14_deb_contents.log" "./usr/share/man/man1/terlg.1.gz"
        if command -v ar >/dev/null 2>&1; then
            ar t "${DEB_FILE}" > "${WORK_DIR}/t14_deb_ar.log"
            assert_contains "${WORK_DIR}/t14_deb_ar.log" "control.tar.xz"
            assert_contains "${WORK_DIR}/t14_deb_ar.log" "data.tar.xz"
        fi
    fi
    bash "${REPO_ROOT}/packaging/fedora/build-rpm.sh" --spec-only --out-dir "${PKG_OUT}/rpm" > "${WORK_DIR}/t14_rpm.log" 2>&1
    assert_file_exists "${PKG_OUT}/rpm/SPECS/terlg.spec"
    bash "${REPO_ROOT}/packaging/arch/build-pkgbuild.sh" --local --out-dir "${PKG_OUT}/arch" > "${WORK_DIR}/t14_arch.log" 2>&1
    assert_file_exists "${PKG_OUT}/arch/PKGBUILD"
    pass "Packaging scripts verification (DEB archive, RPM spec, Arch PKGBUILD)"
fi

# ---------------------------------------------------------------------------
# 15. Source-build fallback (runs full source build when compiler + make/cmake exist)
# ---------------------------------------------------------------------------
if (command -v c++ >/dev/null 2>&1 || command -v g++ >/dev/null 2>&1 || command -v clang++ >/dev/null 2>&1) && \
   (command -v make >/dev/null 2>&1 || command -v cmake >/dev/null 2>&1); then
    PREFIX_SRC="${WORK_DIR}/prefix-src"
    PATH="${TEST_PATH}" \
    bash "${REPO_ROOT}/scripts/install.sh" --from-source --prefix "${PREFIX_SRC}" > "${WORK_DIR}/t14_src.log" 2>&1
    assert_file_exists "${PREFIX_SRC}/bin/terlg"
    EXPECTED_VER="terlg $(tr -d ' \t\r\n' < "${REPO_ROOT}/VERSION")"
    [ "$("${PREFIX_SRC}/bin/terlg" --version)" = "${EXPECTED_VER}" ] || fail "Source-built binary version mismatch"
    bash "${REPO_ROOT}/scripts/uninstall.sh" --prefix "${PREFIX_SRC}" > "${WORK_DIR}/t14_src_un.log" 2>&1
    assert_file_missing "${PREFIX_SRC}/bin/terlg"
    pass "Source-build fallback (--from-source) build, install, verify, and uninstall"
else
    printf '  [SKIP] Source-build fallback test (no C++ compiler + make/cmake installed)\n'
fi

printf 'All %d installer & distribution tests passed!\n' "${PASS_COUNT}"
