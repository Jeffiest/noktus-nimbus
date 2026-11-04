#!/bin/bash
# Runs a command in the Flatpak SDK with the real GPU, Chronicle, this repo and MoonSea reachable. The game data is read-only.
DATA="$HOME/.var/app/org.themoonpeople.Chronicle/data/chronicle/data"
exec flatpak run --device=all --socket=x11 \
    --filesystem=/mnt/Home/GitHub/Chronicle --filesystem=/mnt/Home/GitHub/noktus-nimbus --filesystem=/mnt/Home/GitHub/MoonSea \
    --filesystem="$DATA":ro \
    --env=DC_DATA="$DATA" --env=DC_SAVE_SOURCE=/mnt/Home/GitHub/MoonSea/disc-derived/fixture \
    --command=bash org.freedesktop.Sdk//26.08 -c "$1"
