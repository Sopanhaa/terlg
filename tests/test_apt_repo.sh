#!/usr/bin/env bash
# End-to-end offline cryptographic test suite for TERLG's signed APT repository
# generator (scripts/build-apt-repo.sh). Uses ephemeral /tmp GPG keys only.
set -euo pipefail
IFS=$'\n\t'

SCRIPT_DIR="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -P -- "${SCRIPT_DIR}/.." && pwd)"

WORK_DIR="$(mktemp -d "${TMPDIR:-/tmp}/terlg-apt-tests.XXXXXX")"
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

assert_file() {
    [ -f "$1" ] || fail "Expected file to exist: $1"
}

generate_test_gpg_key() {
    local home_dir="$1"
    local name="$2"
    local email="$3"
    local passphrase="$4"

    mkdir -p "${home_dir}"
    chmod 700 "${home_dir}"

    local batch="${WORK_DIR}/gpg-batch-${RANDOM}.txt"
    if [ -n "${passphrase}" ]; then
        cat > "${batch}" <<EOF
%echo Generating ephemeral TERLG test GPG key
Key-Type: eddsa
Key-Curve: ed25519
Key-Usage: sign
Name-Real: ${name}
Name-Email: ${email}
Expire-Date: 1d
Passphrase: ${passphrase}
%commit
EOF
    else
        cat > "${batch}" <<EOF
%echo Generating ephemeral TERLG test GPG key
%no-protection
Key-Type: eddsa
Key-Curve: ed25519
Key-Usage: sign
Name-Real: ${name}
Name-Email: ${email}
Expire-Date: 1d
%commit
EOF
    fi

    GNUPGHOME="${home_dir}" gpg --batch --quiet --generate-key "${batch}" >/dev/null 2>&1
    rm -f "${batch}"
}

printf 'Running TERLG signed APT repository test suite...\n'

# ---------------------------------------------------------------------------
# 1. Build multi-version, multi-arch test .deb packages
# ---------------------------------------------------------------------------
MOCK_BIN="${WORK_DIR}/terlg-mock"
printf '#!/usr/bin/env bash\nprintf "terlg 1.0.0\\n"\n' > "${MOCK_BIN}"
chmod 0755 "${MOCK_BIN}"

DEBS_V1="${WORK_DIR}/debs-v1"
DEBS_V2="${WORK_DIR}/debs-v2"
mkdir -p "${DEBS_V1}" "${DEBS_V2}"

SOURCE_DATE_EPOCH=1700000000 bash "${REPO_ROOT}/packaging/debian/build-deb.sh" \
    --binary "${MOCK_BIN}" --version 1.0.0 --revision 1 --arch amd64 --out-dir "${DEBS_V1}" >/dev/null
SOURCE_DATE_EPOCH=1700000100 bash "${REPO_ROOT}/packaging/debian/build-deb.sh" \
    --binary "${MOCK_BIN}" --version 1.1.0 --revision 1 --arch amd64 --out-dir "${DEBS_V2}" >/dev/null
SOURCE_DATE_EPOCH=1700000100 bash "${REPO_ROOT}/packaging/debian/build-deb.sh" \
    --binary "${MOCK_BIN}" --version 1.1.0 --revision 1 --arch arm64 --out-dir "${DEBS_V2}" >/dev/null
pass "Built multi-version and multi-arch XZ .deb packages (1.0.0-1 amd64, 1.1.0-1 amd64/arm64)"

# ---------------------------------------------------------------------------
# 2. Generate ephemeral passphrase-protected GPG signing key in /tmp
# ---------------------------------------------------------------------------
GPG_HOME_MAIN="${WORK_DIR}/gnupg-main"
TEST_GPG_PASS="ephemeral-test-passphrase-123"
generate_test_gpg_key "${GPG_HOME_MAIN}" "TERLG Test Signing Key" "test@example.invalid" "${TEST_GPG_PASS}"
pass "Generated ephemeral Ed25519 GPG key in isolated GNUPGHOME"

# ---------------------------------------------------------------------------
# 3. Refuse unsigned build by default when no key is available
# ---------------------------------------------------------------------------
GPG_HOME_EMPTY="${WORK_DIR}/gnupg-empty"
mkdir -p "${GPG_HOME_EMPTY}"
chmod 700 "${GPG_HOME_EMPTY}"
if bash "${REPO_ROOT}/scripts/build-apt-repo.sh" \
    --out-dir "${WORK_DIR}/site-nokey" \
    --debs-dir "${DEBS_V1}" \
    --gpg-homedir "${GPG_HOME_EMPTY}" >/dev/null 2>&1; then
    fail "build-apt-repo.sh should fail when no signing key exists and --allow-unsigned is not set"
fi
pass "Unsigned build rejected by default when no signing key is present"

# ---------------------------------------------------------------------------
# 4. Build initial signed APT repository (1.0.0-1 amd64) with passphrase via env
# ---------------------------------------------------------------------------
SITE_V1="${WORK_DIR}/site-v1"
if ! TERLG_TEST_PASSPHRASE="${TEST_GPG_PASS}" \
    SOURCE_DATE_EPOCH=1700000000 \
    bash "${REPO_ROOT}/scripts/build-apt-repo.sh" \
        --out-dir "${SITE_V1}" \
        --debs-dir "${DEBS_V1}" \
        --gpg-homedir "${GPG_HOME_MAIN}" \
        --passphrase-env TERLG_TEST_PASSPHRASE > "${WORK_DIR}/build-v1.log" 2>&1; then
    cat "${WORK_DIR}/build-v1.log" >&2
    fail "Initial signed APT repository build failed"
fi

assert_file "${SITE_V1}/.nojekyll"
assert_file "${SITE_V1}/index.html"
assert_file "${SITE_V1}/apt/terlg-archive-keyring.gpg"
assert_file "${SITE_V1}/apt/terlg.asc"
assert_file "${SITE_V1}/apt/pool/main/t/terlg/terlg_1.0.0-1_amd64.deb"
assert_file "${SITE_V1}/apt/dists/stable/Release"
assert_file "${SITE_V1}/apt/dists/stable/Release.gpg"
assert_file "${SITE_V1}/apt/dists/stable/InRelease"
assert_file "${SITE_V1}/apt/dists/stable/main/binary-amd64/Packages"
assert_file "${SITE_V1}/apt/dists/stable/main/binary-amd64/Packages.gz"
assert_file "${SITE_V1}/apt/dists/stable/main/binary-amd64/Packages.xz"
pass "Built initial signed APT repository (v1.0.0-1 amd64) with Release, Release.gpg, InRelease"

# ---------------------------------------------------------------------------
# 5. Merge new multi-arch release (1.1.0-1 amd64 + arm64) preserving 1.0.0-1
# ---------------------------------------------------------------------------
SITE_V2="${WORK_DIR}/site-v2"
TERLG_TEST_PASSPHRASE="${TEST_GPG_PASS}" \
SOURCE_DATE_EPOCH=1700000100 \
bash "${REPO_ROOT}/scripts/build-apt-repo.sh" \
    --out-dir "${SITE_V2}" \
    --existing-repo "${SITE_V1}/apt" \
    --debs-dir "${DEBS_V2}" \
    --gpg-homedir "${GPG_HOME_MAIN}" \
    --passphrase-env TERLG_TEST_PASSPHRASE > "${WORK_DIR}/build-v2.log" 2>&1

assert_file "${SITE_V2}/apt/pool/main/t/terlg/terlg_1.0.0-1_amd64.deb"
assert_file "${SITE_V2}/apt/pool/main/t/terlg/terlg_1.1.0-1_amd64.deb"
assert_file "${SITE_V2}/apt/pool/main/t/terlg/terlg_1.1.0-1_arm64.deb"
assert_file "${SITE_V2}/apt/dists/stable/main/binary-amd64/Packages"
assert_file "${SITE_V2}/apt/dists/stable/main/binary-arm64/Packages"

[ "$(grep -c '^Package: terlg$' "${SITE_V2}/apt/dists/stable/main/binary-amd64/Packages")" -eq 2 ] || \
    fail "Expected 2 amd64 versions (1.0.0-1 and 1.1.0-1) in binary-amd64/Packages"
[ "$(grep -c '^Package: terlg$' "${SITE_V2}/apt/dists/stable/main/binary-arm64/Packages")" -eq 1 ] || \
    fail "Expected 1 arm64 version (1.1.0-1) in binary-arm64/Packages"
grep -Fq 'Architectures: amd64 arm64' "${SITE_V2}/apt/dists/stable/Release" || \
    fail "Release missing expected Architectures: amd64 arm64"
grep -Fq 'MD5Sum:' "${SITE_V2}/apt/dists/stable/Release" || fail "Release missing MD5Sum"
grep -Fq 'SHA256:' "${SITE_V2}/apt/dists/stable/Release" || fail "Release missing SHA256"
grep -Fq 'SHA512:' "${SITE_V2}/apt/dists/stable/Release" || fail "Release missing SHA512"
gzip -t "${SITE_V2}/apt/dists/stable/main/binary-amd64/Packages.gz"
xz -t "${SITE_V2}/apt/dists/stable/main/binary-amd64/Packages.xz"
gzip -t "${SITE_V2}/apt/dists/stable/main/binary-arm64/Packages.gz"
xz -t "${SITE_V2}/apt/dists/stable/main/binary-arm64/Packages.xz"
pass "Incremental multi-version & multi-arch merge preserved 1.0.0-1 alongside 1.1.0-1 (amd64/arm64)"

# ---------------------------------------------------------------------------
# 6. Cryptographic verification with gpgv + public-only key hygiene check
# ---------------------------------------------------------------------------
KEYRING="${SITE_V2}/apt/terlg-archive-keyring.gpg"
ASC_KEY="${SITE_V2}/apt/terlg.asc"
gpgv --keyring "${KEYRING}" "${SITE_V2}/apt/dists/stable/Release.gpg" "${SITE_V2}/apt/dists/stable/Release" >/dev/null 2>&1 || \
    fail "gpgv failed on Release.gpg"
gpgv --keyring "${KEYRING}" "${SITE_V2}/apt/dists/stable/InRelease" >/dev/null 2>&1 || \
    fail "gpgv failed on InRelease"

# Verify exported ASCII key dearmors cleanly and verifies the exact same InRelease
DEARMORED="${WORK_DIR}/dearmored.gpg"
gpg --batch --yes --dearmor -o "${DEARMORED}" "${ASC_KEY}"
gpgv --keyring "${DEARMORED}" "${SITE_V2}/apt/dists/stable/InRelease" >/dev/null 2>&1 || \
    fail "Dearmored terlg.asc failed to verify InRelease"

# Verify NO secret key packets were exported into public keyring or .asc file
if gpg --batch --list-packets "${KEYRING}" 2>/dev/null | grep -qi 'secret'; then
    fail "Public keyring unexpectedly contains secret key material!"
fi
if gpg --batch --list-packets "${ASC_KEY}" 2>/dev/null | grep -qi 'secret'; then
    fail "ASCII public key unexpectedly contains secret key material!"
fi
pass "gpgv verified Release.gpg, InRelease, and dearmored terlg.asc (public-key-only verified)"

# ---------------------------------------------------------------------------
# 7. Tamper detection and wrong-key rejection
# ---------------------------------------------------------------------------
TAMPERED_REL="${WORK_DIR}/Release.tampered"
cp "${SITE_V2}/apt/dists/stable/Release" "${TAMPERED_REL}"
printf '\n# tampered\n' >> "${TAMPERED_REL}"
if gpgv --keyring "${KEYRING}" "${SITE_V2}/apt/dists/stable/Release.gpg" "${TAMPERED_REL}" >/dev/null 2>&1; then
    fail "gpgv unexpectedly accepted a tampered Release file!"
fi

TAMPERED_INREL="${WORK_DIR}/InRelease.tampered"
sed 's/Origin: TERLG/Origin: EVIL/' "${SITE_V2}/apt/dists/stable/InRelease" > "${TAMPERED_INREL}"
if gpgv --keyring "${KEYRING}" "${TAMPERED_INREL}" >/dev/null 2>&1; then
    fail "gpgv unexpectedly accepted a tampered InRelease file!"
fi

GPG_HOME_OTHER="${WORK_DIR}/gnupg-other"
generate_test_gpg_key "${GPG_HOME_OTHER}" "Other Untrusted Key" "other@example.invalid" ""
OTHER_KEYRING="${WORK_DIR}/other-keyring.gpg"
GNUPGHOME="${GPG_HOME_OTHER}" gpg --batch --yes --export > "${OTHER_KEYRING}"
if gpgv --keyring "${OTHER_KEYRING}" "${SITE_V2}/apt/dists/stable/InRelease" >/dev/null 2>&1; then
    fail "gpgv unexpectedly accepted signature using an untrusted keyring!"
fi
pass "Tampered Release, tampered InRelease, and untrusted keyring all rejected by gpgv"

# ---------------------------------------------------------------------------
# 8. Verify static index.html contains no JavaScript and lists DEB822 setup
# ---------------------------------------------------------------------------
if grep -qi '<script' "${SITE_V2}/index.html"; then
    fail "index.html must not include JavaScript"
fi
grep -Fq 'Signed-By: /usr/share/keyrings/terlg-archive-keyring.gpg' "${SITE_V2}/index.html" || \
    fail "index.html missing DEB822 Signed-By instructions"
grep -Fq 'Signing Key Fingerprint:' "${SITE_V2}/index.html" || \
    fail "index.html missing signing key fingerprint"
pass "Static index.html verified (DEB822 setup, key fingerprint, zero JavaScript)"

printf 'All %d signed APT repository tests passed!\n' "${PASS_COUNT}"
