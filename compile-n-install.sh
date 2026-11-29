#!/usr/bin/env bash
# Builds the game's Flatpak from this checkout and installs it system-wide.
set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")"

# After a pull or branch switch, Kazarov has to match the branch's pin, or the build mixes old and new code.
git submodule update --init tools/kazarov

port/flatpak.sh
sudo flatpak install --system --reinstall -y noktus-nimbus.flatpak

echo "Installed $(git branch --show-current) at $(git rev-parse --short HEAD)"
flatpak info io.github.sirfancybacon.noktus-nimbus | grep Commit
