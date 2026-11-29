#!/bin/sh
# fetch <url> <sha256> <file>: downloads <url> to <file>, and fails, removing it, unless its SHA-256 is the one given.
set -eu
curl -fsSL --retry 3 -o "$3" "$1"
if ! echo "$2  $3" | sha256sum -c - >/dev/null 2>&1; then
    echo "fetch: $1 isn't the file expected (SHA-256 $(sha256sum "$3" | cut -c1-64), not $2)" >&2
    rm -f "$3"
    exit 1
fi
