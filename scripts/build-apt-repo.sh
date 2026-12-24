#!/usr/bin/env bash
# Build and GPG-sign a standards-compliant APT repository for TERLG
# suitable for static hosting (e.g., GitHub Pages).
set -euo pipefail
IFS=$'\n\t'

OUT_DIR=""
EXISTING_REPO=""
SUITE="stable"
COMPONENT="main"
ORIGIN="TERLG"
LABEL="TERLG APT Repository"
REPO_URL="https://sopanhaa.github.io/terlg/apt"
GPG_KEY=""
GPG_HOMEDIR=""
PASSPHRASE_ENV=""
ALLOW_UNSIGNED=0
VERIFY=1
DEB_DIRS=()
DEB_FILES=()

TMP_WORK=""
cleanup() {
    if [ -n "${TMP_WORK}" ] && [ -d "${TMP_WORK}" ]; then
        rm -rf "${TMP_WORK}"
    fi
}
trap cleanup EXIT HUP INT TERM

info() { printf '[apt-repo] %s\n' "$*"; }
err()  { printf '[apt-repo] ERROR: %s\n' "$*" >&2; }
die()  { err "$*"; exit 1; }

usage() {
    cat <<'EOF'
Usage: scripts/build-apt-repo.sh --out-dir DIR [OPTIONS] [FILE.deb ...]

Generate and GPG-sign an APT repository layout from one or more .deb packages.

Required:
  --out-dir DIR           Output site root directory (creates <DIR>/apt, index.html, .nojekyll)

Package inputs (at least one .deb required):
  --debs-dir DIR          Directory containing .deb files (may be repeated)
  --existing-repo DIR     Existing apt/ directory whose pool/ .deb files should be preserved
  FILE.deb ...            Explicit .deb file paths

Repository metadata options:
  --suite NAME            APT suite/codename (default: stable)
  --component NAME        APT component (default: main)
  --origin NAME           Release Origin field (default: TERLG)
  --label NAME            Release Label field (default: TERLG APT Repository)
  --repo-url URL          Public APT base URL for index.html (default: https://sopanhaa.github.io/terlg/apt)

GPG signing options:
  --gpg-key KEY_ID        GPG key ID or fingerprint (auto-detected if 1 secret key exists)
  --gpg-homedir DIR       GNUPGHOME directory containing the signing key
  --passphrase-env VAR    Environment variable name holding key passphrase (passed via stdin)
  --allow-unsigned        Allow building an unsigned preview repo (NOT for production)
  --no-verify             Skip post-sign gpgv and Release checksum verification
  -h, --help              Show this help message
EOF
}

require_cmd() {
    command -v "$1" >/dev/null 2>&1 || die "Required tool not found in PATH: $1"
}

rfc2822_date() {
    if [ -n "${SOURCE_DATE_EPOCH:-}" ]; then
        LC_ALL=C date -u -d "@${SOURCE_DATE_EPOCH}" -R
    else
        LC_ALL=C date -u -R
    fi
}

gpg_base_args() {
    local -n _out=$1
    _out=(--batch --yes --no-tty)
    if [ -n "${GPG_HOMEDIR}" ]; then
        _out+=(--homedir "${GPG_HOMEDIR}")
    fi
}

run_gpg_sign() {
    local args=()
    gpg_base_args args
    args+=(--digest-algo SHA512 --pinentry-mode loopback)
    if [ -n "${PASSPHRASE_ENV}" ]; then
        local pass="${!PASSPHRASE_ENV-}"
        if [ -n "${pass}" ]; then
            printf '%s\n' "${pass}" | gpg "${args[@]}" --passphrase-fd 0 "$@"
            return 0
        fi
    fi
    gpg "${args[@]}" "$@"
}

pool_prefix_for() {
    local pkg="$1"
    case "${pkg}" in
        lib?*) printf '%s' "${pkg:0:4}" ;;
        *)     printf '%s' "${pkg:0:1}" ;;
    esac
}

verify_release_hashes() {
    local dist_dir="$1"
    local release_file="${dist_dir}/Release"
    local in_sha256=0
    local checked=0
    local line hash expected_size relpath actual_size actual_hash

    while IFS= read -r line || [ -n "${line}" ]; do
        case "${line}" in
            "SHA256:")
                in_sha256=1
                continue
                ;;
            " "*)
                if [ "${in_sha256}" -eq 1 ]; then
                    IFS=' ' read -r hash expected_size relpath <<< "${line}"
                    local target="${dist_dir}/${relpath}"
                    [ -f "${target}" ] || die "Verification failed: missing file ${relpath}"
                    actual_size="$(wc -c < "${target}" | tr -d '[:space:]')"
                    [ "${actual_size}" = "${expected_size}" ] || \
                        die "Verification failed: size mismatch for ${relpath} (expected ${expected_size}, got ${actual_size})"
                    actual_hash="$(sha256sum -- "${target}" | awk '{print $1}')"
                    [ "${actual_hash}" = "${hash}" ] || \
                        die "Verification failed: SHA-256 mismatch for ${relpath}"
                    checked=$((checked + 1))
                fi
                ;;
            *)
                in_sha256=0
                ;;
        esac
    done < "${release_file}"

    [ "${checked}" -gt 0 ] || die "Verification failed: no SHA256 entries found in Release"
    info "Verified ${checked} indexed file(s) against Release SHA256 digests and sizes."
}

write_index_html() {
    local out_html="$1"
    local repo_url="$2"
    local suite="$3"
    local component="$4"
    local archs="$5"
    local key_fpr="$6"

    local fpr_block=""
    if [ -n "${key_fpr}" ]; then
        fpr_block="<p><strong>Signing Key Fingerprint:</strong> <code>${key_fpr}</code></p>"
    fi

    cat > "${out_html}" <<EOF
<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>TERLG APT Repository</title>
  <style>
    body { font-family: system-ui, -apple-system, sans-serif; max-width: 820px; margin: 2rem auto; padding: 0 1rem; line-height: 1.6; color: #1f2328; }
    pre { background: #f6f8fa; padding: 1rem; border-radius: 6px; overflow-x: auto; border: 1px solid #d0d7de; }
    code { font-family: ui-monospace, SFMono-Regular, Menlo, monospace; }
    h1, h2 { border-bottom: 1px solid #d8dee4; padding-bottom: 0.3rem; }
  </style>
</head>
<body>
  <h1>TERLG Signed APT Repository</h1>
  <p>Official APT repository for <strong>TERLG (Terminal Lyrics)</strong> supporting Ubuntu, Kubuntu, and Debian (<code>${archs}</code>).</p>
  ${fpr_block}

  <h2>1. Install the Repository Signing Key</h2>
  <pre><code>sudo install -d -m 0755 /usr/share/keyrings
curl -fsSL ${repo_url}/terlg-archive-keyring.gpg | sudo tee /usr/share/keyrings/terlg-archive-keyring.gpg &gt;/dev/null
sudo chmod 0644 /usr/share/keyrings/terlg-archive-keyring.gpg</code></pre>

  <h2>2. Add the APT Source (DEB822 Format)</h2>
  <pre><code>sudo tee /etc/apt/sources.list.d/terlg.sources &gt;/dev/null &lt;&lt;'EOF'
Types: deb
URIs: ${repo_url}
Suites: ${suite}
Components: ${component}
Signed-By: /usr/share/keyrings/terlg-archive-keyring.gpg
EOF</code></pre>

  <h2>3. Install TERLG</h2>
  <pre><code>sudo apt-get update
sudo apt-get install -y terlg
terlg --version
terlg --check</code></pre>

  <h2>4. Upgrade &amp; Uninstall</h2>
  <pre><code># Upgrade
sudo apt-get update &amp;&amp; sudo apt-get install --only-upgrade -y terlg

# Uninstall package and remove repository
sudo apt-get remove -y terlg
sudo rm -f /etc/apt/sources.list.d/terlg.sources /usr/share/keyrings/terlg-archive-keyring.gpg
sudo apt-get update</code></pre>

  <p>Source code &amp; documentation: <a href="https://github.com/Sopanhaa/terlg">https://github.com/Sopanhaa/terlg</a></p>
</body>
</html>
EOF
}

main() {
    while [ "$#" -gt 0 ]; do
        case "$1" in
            --out-dir)
                shift; [ "$#" -gt 0 ] || die "--out-dir requires a directory."
                OUT_DIR="$1"
                ;;
            --debs-dir)
                shift; [ "$#" -gt 0 ] || die "--debs-dir requires a directory."
                DEB_DIRS+=("$1")
                ;;
            --existing-repo)
                shift; [ "$#" -gt 0 ] || die "--existing-repo requires a directory."
                EXISTING_REPO="$1"
                ;;
            --suite)
                shift; [ "$#" -gt 0 ] || die "--suite requires a value."
                SUITE="$1"
                ;;
            --component)
                shift; [ "$#" -gt 0 ] || die "--component requires a value."
                COMPONENT="$1"
                ;;
            --origin)
                shift; [ "$#" -gt 0 ] || die "--origin requires a value."
                ORIGIN="$1"
                ;;
            --label)
                shift; [ "$#" -gt 0 ] || die "--label requires a value."
                LABEL="$1"
                ;;
            --repo-url)
                shift; [ "$#" -gt 0 ] || die "--repo-url requires a URL."
                REPO_URL="${1%/}"
                ;;
            --gpg-key)
                shift; [ "$#" -gt 0 ] || die "--gpg-key requires a key ID or fingerprint."
                GPG_KEY="$1"
                ;;
            --gpg-homedir)
                shift; [ "$#" -gt 0 ] || die "--gpg-homedir requires a directory."
                GPG_HOMEDIR="$1"
                ;;
            --passphrase-env)
                shift; [ "$#" -gt 0 ] || die "--passphrase-env requires a variable name."
                PASSPHRASE_ENV="$1"
                ;;
            --allow-unsigned) ALLOW_UNSIGNED=1 ;;
            --no-verify) VERIFY=0 ;;
            -h|--help) usage; exit 0 ;;
            -*) die "Unknown option: $1 (use --help for usage)" ;;
            *) DEB_FILES+=("$1") ;;
        esac
        shift
    done

    [ -n "${OUT_DIR}" ] || die "--out-dir is required."
    [[ "${SUITE}" =~ ^[a-z0-9._-]+$ ]] || die "Invalid --suite name: ${SUITE}"
    [[ "${COMPONENT}" =~ ^[a-z0-9._-]+$ ]] || die "Invalid --component name: ${COMPONENT}"
    if [ -n "${PASSPHRASE_ENV}" ] && [[ ! "${PASSPHRASE_ENV}" =~ ^[A-Za-z_][A-Za-z0-9_]*$ ]]; then
        die "Invalid --passphrase-env variable name: ${PASSPHRASE_ENV}"
    fi

    local cmd
    for cmd in dpkg-deb dpkg-scanpackages gzip xz md5sum sha256sum sha512sum; do
        require_cmd "${cmd}"
    done
    if [ "${ALLOW_UNSIGNED}" -eq 0 ]; then
        require_cmd gpg
        if [ "${VERIFY}" -eq 1 ]; then
            require_cmd gpgv
        fi
    fi

    # Collect all candidate .deb files (existing repo pool + specified dirs + explicit files)
    local all_debs=()
    local d f
    if [ -n "${EXISTING_REPO}" ]; then
        local existing_pool="${EXISTING_REPO%/}/pool"
        if [ -d "${existing_pool}" ]; then
            while IFS= read -r f; do
                [ -n "${f}" ] && all_debs+=("${f}")
            done < <(find "${existing_pool}" -type f -name '*.deb' | LC_ALL=C sort)
        fi
    fi
    for d in "${DEB_DIRS[@]}"; do
        [ -d "${d}" ] || die "--debs-dir does not exist: ${d}"
        while IFS= read -r f; do
            [ -n "${f}" ] && all_debs+=("${f}")
        done < <(find "${d}" -type f -name '*.deb' | LC_ALL=C sort)
    done
    for f in "${DEB_FILES[@]}"; do
        [ -f "${f}" ] || die ".deb file not found: ${f}"
        all_debs+=("${f}")
    done

    [ "${#all_debs[@]}" -gt 0 ] || die "No .deb files found to publish."

    # Stage into a fresh temporary directory before publishing to OUT_DIR
    TMP_WORK="$(mktemp -d "${TMPDIR:-/tmp}/terlg-apt-repo.XXXXXX")"
    local site_stage="${TMP_WORK}/site"
    local apt_dir="${site_stage}/apt"
    local dist_dir="${apt_dir}/dists/${SUITE}"
    mkdir -p "${apt_dir}/pool/${COMPONENT}" "${dist_dir}/${COMPONENT}"

    # Populate pool/ and track unique architectures
    declare -A arch_map=()
    local pkg_count=0
    local deb pkg arch ver prefix target_dir target_name
    for deb in "${all_debs[@]}"; do
        pkg="$(dpkg-deb --field "${deb}" Package 2>/dev/null | tr -d '[:space:]')" || \
            die "Failed to read Package metadata from ${deb}"
        arch="$(dpkg-deb --field "${deb}" Architecture 2>/dev/null | tr -d '[:space:]')" || \
            die "Failed to read Architecture metadata from ${deb}"
        ver="$(dpkg-deb --field "${deb}" Version 2>/dev/null | tr -d '[:space:]')" || \
            die "Failed to read Version metadata from ${deb}"

        [[ "${pkg}" =~ ^[a-z0-9][a-z0-9+.-]+$ ]] || die "Invalid Debian package name '${pkg}' in ${deb}"
        [[ "${arch}" =~ ^[a-z0-9-]+$ ]] || die "Invalid Debian architecture '${arch}' in ${deb}"
        [ -n "${ver}" ] || die "Missing Version field in ${deb}"

        prefix="$(pool_prefix_for "${pkg}")"
        target_dir="${apt_dir}/pool/${COMPONENT}/${prefix}/${pkg}"
        target_name="${pkg}_${ver}_${arch}.deb"
        mkdir -p "${target_dir}"
        install -m 0644 "${deb}" "${target_dir}/${target_name}"
        arch_map["${arch}"]=1
        pkg_count=$((pkg_count + 1))
    done

    local archs=()
    local a
    while IFS= read -r a; do
        [ -n "${a}" ] && archs+=("${a}")
    done < <(printf '%s\n' "${!arch_map[@]}" | LC_ALL=C sort)

    [ "${#archs[@]}" -gt 0 ] || die "No package architectures discovered."
    local archs_joined
    archs_joined="$(IFS=' '; printf '%s' "${archs[*]}")"
    info "Indexed ${pkg_count} .deb package(s) across architecture(s): ${archs_joined}"

    # Generate Packages, Packages.gz, Packages.xz, and component Release per architecture
    for a in "${archs[@]}"; do
        local bin_dir="${dist_dir}/${COMPONENT}/binary-${a}"
        mkdir -p "${bin_dir}"
        (
            cd "${apt_dir}"
            dpkg-scanpackages --multiversion --arch "${a}" "pool/${COMPONENT}"
        ) > "${bin_dir}/Packages"
        gzip -9n -c "${bin_dir}/Packages" > "${bin_dir}/Packages.gz"
        xz -c "${bin_dir}/Packages" > "${bin_dir}/Packages.xz"
        cat > "${bin_dir}/Release" <<EOF
Archive: ${SUITE}
Component: ${COMPONENT}
Origin: ${ORIGIN}
Label: ${LABEL}
Architecture: ${a}
EOF
        chmod 0644 "${bin_dir}/Packages" "${bin_dir}/Packages.gz" "${bin_dir}/Packages.xz" "${bin_dir}/Release"
    done

    # Generate top-level dists/<suite>/Release with MD5Sum, SHA256, and SHA512
    local release_file="${dist_dir}/Release"
    local rel_files=()
    local rf
    while IFS= read -r rf; do
        [ -n "${rf}" ] && rel_files+=("${rf}")
    done < <(cd "${dist_dir}" && find "${COMPONENT}" -type f | LC_ALL=C sort)

    local release_date
    release_date="$(rfc2822_date)"
    {
        printf 'Origin: %s\n' "${ORIGIN}"
        printf 'Label: %s\n' "${LABEL}"
        printf 'Suite: %s\n' "${SUITE}"
        printf 'Codename: %s\n' "${SUITE}"
        printf 'Date: %s\n' "${release_date}"
        printf 'Architectures: %s\n' "${archs_joined}"
        printf 'Components: %s\n' "${COMPONENT}"
        printf 'Description: Signed APT repository for TERLG (Terminal Lyrics)\n'

        printf 'MD5Sum:\n'
        for rf in "${rel_files[@]}"; do
            local sz h
            sz="$(wc -c < "${dist_dir}/${rf}" | tr -d '[:space:]')"
            h="$(md5sum -- "${dist_dir}/${rf}" | awk '{print $1}')"
            printf ' %s %16s %s\n' "${h}" "${sz}" "${rf}"
        done

        printf 'SHA256:\n'
        for rf in "${rel_files[@]}"; do
            local sz h
            sz="$(wc -c < "${dist_dir}/${rf}" | tr -d '[:space:]')"
            h="$(sha256sum -- "${dist_dir}/${rf}" | awk '{print $1}')"
            printf ' %s %16s %s\n' "${h}" "${sz}" "${rf}"
        done

        printf 'SHA512:\n'
        for rf in "${rel_files[@]}"; do
            local sz h
            sz="$(wc -c < "${dist_dir}/${rf}" | tr -d '[:space:]')"
            h="$(sha512sum -- "${dist_dir}/${rf}" | awk '{print $1}')"
            printf ' %s %16s %s\n' "${h}" "${sz}" "${rf}"
        done
    } > "${release_file}"
    chmod 0644 "${release_file}"

    local key_fpr=""
    if [ "${ALLOW_UNSIGNED}" -eq 0 ]; then
        local gpg_args=()
        gpg_base_args gpg_args

        if [ -z "${GPG_KEY}" ]; then
            local secret_fprs=()
            local line
            while IFS= read -r line; do
                [ -n "${line}" ] && secret_fprs+=("${line}")
            done < <(gpg "${gpg_args[@]}" --list-secret-keys --with-colons | awk -F: '/^sec:/ {getline; if ($1 == "fpr") print $10}')

            if [ "${#secret_fprs[@]}" -eq 0 ]; then
                die "No GPG secret key found. Import a signing key (or set --gpg-homedir / --gpg-key)."
            elif [ "${#secret_fprs[@]}" -gt 1 ]; then
                die "Multiple GPG secret keys found; specify one explicitly with --gpg-key."
            fi
            GPG_KEY="${secret_fprs[0]}"
        fi

        key_fpr="$(gpg "${gpg_args[@]}" --list-keys --with-colons "${GPG_KEY}" | awk -F: '/^pub:/ {getline; if ($1 == "fpr") { print $10; exit }}')"
        [ -n "${key_fpr}" ] || die "Could not resolve GPG public key fingerprint for: ${GPG_KEY}"

        # Export ONLY public key material (binary keyring + ASCII-armored copy)
        local keyring_file="${apt_dir}/terlg-archive-keyring.gpg"
        local asc_file="${apt_dir}/terlg.asc"
        gpg "${gpg_args[@]}" --export "${GPG_KEY}" > "${keyring_file}"
        gpg "${gpg_args[@]}" --armor --export "${GPG_KEY}" > "${asc_file}"
        [ -s "${keyring_file}" ] || die "Exported public GPG keyring is empty."
        [ -s "${asc_file}" ] || die "Exported ASCII-armored public GPG key is empty."
        chmod 0644 "${keyring_file}" "${asc_file}"

        # Sign Release -> Release.gpg (detached) and InRelease (clearsigned)
        run_gpg_sign --detach-sign --armor --local-user "${GPG_KEY}" \
            --output "${dist_dir}/Release.gpg" "${release_file}"
        run_gpg_sign --clearsign --local-user "${GPG_KEY}" \
            --output "${dist_dir}/InRelease" "${release_file}"
        chmod 0644 "${dist_dir}/Release.gpg" "${dist_dir}/InRelease"

        info "Signed Release -> Release.gpg and InRelease with key ${key_fpr}."

        if [ "${VERIFY}" -eq 1 ]; then
            gpgv --keyring "${keyring_file}" "${dist_dir}/Release.gpg" "${release_file}" >/dev/null 2>&1 || \
                die "gpgv failed to verify Release.gpg against terlg-archive-keyring.gpg"
            gpgv --keyring "${keyring_file}" "${dist_dir}/InRelease" >/dev/null 2>&1 || \
                die "gpgv failed to verify InRelease against terlg-archive-keyring.gpg"
            info "Verified Release.gpg and InRelease signatures cleanly with gpgv."
        fi
    else
        info "WARNING: --allow-unsigned specified; skipping GPG signing (preview only)."
    fi

    if [ "${VERIFY}" -eq 1 ]; then
        verify_release_hashes "${dist_dir}"
    fi

    # Write static GitHub Pages landing page and .nojekyll
    : > "${site_stage}/.nojekyll"
    write_index_html "${site_stage}/index.html" "${REPO_URL}" "${SUITE}" "${COMPONENT}" "${archs_joined}" "${key_fpr}"
    chmod 0644 "${site_stage}/.nojekyll" "${site_stage}/index.html"

    # Publish staged output cleanly into OUT_DIR
    mkdir -p "${OUT_DIR}"
    rm -rf "${OUT_DIR}/apt" "${OUT_DIR}/index.html" "${OUT_DIR}/.nojekyll"
    cp -a "${site_stage}/." "${OUT_DIR}/"

    info "APT repository built successfully at ${OUT_DIR}/apt"
}

main "$@"
