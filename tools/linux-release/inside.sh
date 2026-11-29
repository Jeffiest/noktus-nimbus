#!/usr/bin/env bash
# The release build, run inside the container by build.sh: inside.sh <version> <output folder>.
set -euo pipefail

version=$1
out=$2
build=$out/build
folder=$out/noktus-$version-linux-x64
zip=$out/noktus-$version-linux-x64.zip

# libc++ is linked in, so the binaries need no C++ library from the player's system; lld as Chronicle's other builds link.
cmake -S . -B "$build" -G Ninja -DPLATFORM=PC -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_CXX_FLAGS=-stdlib=libc++ \
    "-DCMAKE_EXE_LINKER_FLAGS=-stdlib=libc++ -static-libstdc++ -fuse-ld=lld" \
    "-DCMAKE_SHARED_LINKER_FLAGS=-stdlib=libc++ -static-libstdc++ -fuse-ld=lld" \
    -DDC_BUILD_TESTS=OFF "-DNOKTUS_RELEASE_VERSION=$version"
cmake --build "$build"

rm -rf "$folder" "$zip"
bash tools/release.sh "$build" "$folder" "$version"
python3 tools/linux-release/check.py "$folder"
# Stored with each file's mode, so the programs stay executable; the files at the archive's top, as the launcher's updates expect.
(cd "$folder" && zip -q -r -X "$zip" .)
