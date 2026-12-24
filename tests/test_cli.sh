#!/bin/sh
set -eu
binary=$1
temporary_dir=$(mktemp -d)
trap 'rm -rf "$temporary_dir"' EXIT HUP INT TERM

"$binary" --help >"$temporary_dir/help"
for expected_flag in '--player' '--refresh' '--offset' '--version' '--check'; do
    if ! grep -q -- "$expected_flag" "$temporary_dir/help"; then
        printf 'FAIL: command-line help is missing %s\n' "$expected_flag" >&2
        exit 1
    fi
done

"$binary" --version >"$temporary_dir/version"
"$binary" -V >"$temporary_dir/version_short"
if ! grep -Eq '^terlg [0-9]+\.[0-9]+\.[0-9]+' "$temporary_dir/version"; then
    cat "$temporary_dir/version" >&2
    printf '%s\n' 'FAIL: --version output has unexpected format' >&2
    exit 1
fi
if ! cmp -s "$temporary_dir/version" "$temporary_dir/version_short"; then
    printf '%s\n' 'FAIL: -V output does not match --version' >&2
    exit 1
fi

# Test --check with mocked runtime dependencies
mock_ok_dir="$temporary_dir/mock-ok"
mkdir -p "$mock_ok_dir"
cat >"$mock_ok_dir/playerctl" <<'EOF'
#!/bin/sh
if [ "${1-}" = "--version" ]; then
    printf '%s\n' 'v2.4.1'
elif [ "${1-}" = "--list-all" ]; then
    printf '%s\n' 'spotify'
fi
EOF
cat >"$mock_ok_dir/curl" <<'EOF'
#!/bin/sh
if [ "${1-}" = "--version" ]; then
    printf '%s\n' 'curl 8.5.0 (x86_64-pc-linux-gnu)'
fi
EOF
chmod +x "$mock_ok_dir/playerctl" "$mock_ok_dir/curl"

if ! PATH="$mock_ok_dir" "$binary" --check >"$temporary_dir/check_ok" 2>"$temporary_dir/check_ok_err"; then
    cat "$temporary_dir/check_ok" "$temporary_dir/check_ok_err" >&2
    printf '%s\n' 'FAIL: --check failed when dependencies were available' >&2
    exit 1
fi
for expected_text in '[OK]' 'playerctl' 'curl' 'spotify' 'Status: OK'; do
    if ! grep -Fq -- "$expected_text" "$temporary_dir/check_ok"; then
        cat "$temporary_dir/check_ok" >&2
        printf 'FAIL: --check output missing: %s\n' "$expected_text" >&2
        exit 1
    fi
done

# Test --check when playerctl is missing
mock_no_playerctl="$temporary_dir/mock-no-playerctl"
mkdir -p "$mock_no_playerctl"
cp "$mock_ok_dir/curl" "$mock_no_playerctl/curl"
if PATH="$mock_no_playerctl" "$binary" --check >"$temporary_dir/check_missing" 2>&1; then
    printf '%s\n' 'FAIL: --check succeeded despite missing playerctl' >&2
    exit 1
fi
if ! grep -Fq -- '[MISSING]' "$temporary_dir/check_missing" || ! grep -Fq -- 'playerctl' "$temporary_dir/check_missing"; then
    cat "$temporary_dir/check_missing" >&2
    printf '%s\n' 'FAIL: --check did not report missing playerctl' >&2
    exit 1
fi

expect_failure() {
    expected=$1
    shift
    if "$binary" "$@" >"$temporary_dir/out" 2>"$temporary_dir/error"; then
        printf 'FAIL: invalid arguments succeeded: %s\n' "$*" >&2
        exit 1
    fi
    if ! grep -q -- "$expected" "$temporary_dir/error"; then
        cat "$temporary_dir/error" >&2
        printf 'FAIL: expected error: %s\n' "$expected" >&2
        exit 1
    fi
}
expect_failure 'at least 0.1' --refresh 0.01
expect_failure 'finite number' --refresh nan
expect_failure 'finite number' --offset inf
expect_failure 'finite number' --offset 1abc
expect_failure 'requires a value' --player
expect_failure 'nonempty player' --player=
expect_failure 'Unknown option' --unknown
expect_failure 'Unknown option' --version=1
printf '%s\n' 'CLI tests passed.'
