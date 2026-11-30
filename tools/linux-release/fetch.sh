#!/bin/sh
# fetch <url> <sha256> <file>: downloads <url> to <file>, and fails, removing it, unless its SHA-256 is the one given.
set -eu
# Every error is retried, not only the timeouts and few HTTP errors curl retries by default: a GitHub download failed CI once
# (2026-11-30) and came down when tried again.
curl -fsSL --retry 5 --retry-all-errors --retry-delay 5 -o "$3" "$1"
if ! echo "$2  $3" | sha256sum -c - >/dev/null 2>&1; then
    echo "fetch: $1 isn't the file expected (SHA-256 $(sha256sum "$3" | cut -c1-64), not $2)" >&2
    rm -f "$3"
    exit 1
fi
