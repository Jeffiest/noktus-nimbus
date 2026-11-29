#!/usr/bin/env bash
# Builds the Linux release in a container of Ubuntu 22.04 (Containerfile beside this), so that it runs on Ubuntu 22.04 and later, Linux Mint
# 21 and later and Debian 12 and later, whatever this machine runs:
#   tools/linux-release/build.sh <version> [output folder]
# writes <output folder>/noktus-<version>-linux-x64.zip, its files at the top, and the folder it was made from beside it. The output folder is
# port/build/linux-release by default. Podman is used where there is one, Docker otherwise. The working tree is built as it is: bring the
# submodules to their pins first (git submodule update --init tools/kazarov tools/noktus).
set -euo pipefail

version=${1:?usage: tools/linux-release/build.sh <version> [output folder]}
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
root=$(cd "$here/../.." && pwd)
out=${2:-$root/port/build/linux-release}
mkdir -p "$out"
out=$(cd "$out" && pwd)
case "$out" in
    "$root"/*) ;;
    *) echo "linux-release: the output folder must be inside the repository, which the container sees: $out" >&2; exit 1 ;;
esac
inside=/src/${out#"$root"/}

if command -v podman >/dev/null 2>&1; then
    engine=podman
    # Files the container writes are the user's own, as rootless Podman maps them.
    run_as=()
else
    engine=docker
    run_as=(--user "$(id -u):$(id -g)" --env HOME=/tmp)
fi
image=noktus-linux-release:22.04
"$engine" build --tag "$image" --file "$here/Containerfile" "$here"
"$engine" run --rm "${run_as[@]}" --volume "$root:/src" --workdir /src "$image" \
    bash tools/linux-release/inside.sh "$version" "$inside"
echo "linux-release: $out/noktus-$version-linux-x64.zip"
