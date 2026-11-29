#!/usr/bin/env bash
# Generates rust/beat-leveler-ffi/include/beat_leveler_ffi.h with a pinned cbindgen.
#
#   scripts/rust-header.sh            regenerate the header (installs cbindgen into build/tools if missing)
#   scripts/rust-header.sh --check    exit 1 if the committed header is stale, 77 if cbindgen is missing
set -euo pipefail

CBINDGEN_VERSION="0.29.4"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CRATE="$ROOT/rust/beat-leveler-ffi"
HEADER="$CRATE/include/beat_leveler_ffi.h"
TOOLS="$ROOT/build/tools/cbindgen-$CBINDGEN_VERSION"

find_cbindgen()
{
    for candidate in "$TOOLS/bin/cbindgen" "$(command -v cbindgen || true)"; do
        if [ -n "$candidate" ] && [ -x "$candidate" ] \
            && [ "$("$candidate" --version)" = "cbindgen $CBINDGEN_VERSION" ]; then
            echo "$candidate"
            return 0
        fi
    done
    return 1
}

check=0
[ "${1:-}" = "--check" ] && check=1

if ! cbindgen="$(find_cbindgen)"; then
    if [ "$check" -eq 1 ]; then
        echo "cbindgen $CBINDGEN_VERSION not found; run 'make rust-header' once to install it into build/tools" >&2
        exit 77
    fi
    cargo install cbindgen --version "$CBINDGEN_VERSION" --locked --root "$TOOLS"
    cbindgen="$TOOLS/bin/cbindgen"
fi

if [ "$check" -eq 1 ]; then
    generated="$(mktemp)"
    trap 'rm -f "$generated"' EXIT
    (cd "$CRATE" && "$cbindgen" --quiet --config cbindgen.toml --output "$generated")
    if ! diff -u "$HEADER" "$generated"; then
        echo "$HEADER is stale; run 'make rust-header' and commit it" >&2
        exit 1
    fi
    echo "header is up to date"
else
    (cd "$CRATE" && "$cbindgen" --quiet --config cbindgen.toml --output "$HEADER")
    echo "wrote $HEADER"
fi
