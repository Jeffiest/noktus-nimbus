#!/usr/bin/env bash
# Builds the game with Noktus Nimbus and installs it system-wide, in place of the Chronicle Flatpak.
# Noktus has no game of its own yet: this builds Chronicle's noktus branch, with Noktus at the commit that branch pins.
set -euo pipefail

CHRONICLE=/mnt/Home/GitHub/Chronicle
BRANCH=noktus

cd "$CHRONICLE"

current="$(git branch --show-current)"
if [ "$current" != "$BRANCH" ]; then
    echo "Chronicle is on '$current'. Switch to it first: git -C $CHRONICLE checkout $BRANCH" >&2
    exit 1
fi

# After a pull or branch switch, both have to match the branch's pins, or the build mixes old and new code.
git submodule update --init tools/kazarov tools/noktus

port/flatpak.sh
sudo flatpak install --system --reinstall -y noktus-nimbus.flatpak

echo "Installed $BRANCH at $(git rev-parse --short HEAD), Noktus at $(git -C tools/noktus rev-parse --short HEAD)"
flatpak info io.github.sirfancybacon.noktus-nimbus | grep Commit
