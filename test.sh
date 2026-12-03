#!/bin/sh
set -eu
project_dir=$(CDPATH= cd -P -- "$(dirname -- "$0")" && pwd)
exec cargo test --manifest-path "$project_dir/Cargo.toml" "$@"
