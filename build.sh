#!/bin/sh
set -eu
project_dir=$(CDPATH= cd -P -- "$(dirname -- "$0")" && pwd)
if ! command -v cargo >/dev/null 2>&1; then
    printf '%s\n' 'cargo is missing. Install Rust with rustup; see README.md.' >&2
    exit 1
fi
exec cargo build --manifest-path "$project_dir/Cargo.toml" "$@"
