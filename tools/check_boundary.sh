#!/bin/bash
# Fails if Chronicle's game code calls the renderer directly, past the seam in port/src/render. Its types are still allowed for now.
chronicle="${1:-/mnt/Home/GitHub/Chronicle}"
cd "$chronicle" || exit 2
types='UiAnchor|UiAnchorScope|Interp2DScope|Rect|LogicalRect|TextureBinding|DrawState|Vertex2D|Vertex3D|MeshConstants|MeshTransform'
hits=$(git grep -n -E 'gfx::[A-Z][A-Za-z0-9]*\(' -- 'port/src/*.cpp' ':!port/src/tests' ':!port/src/render' ':!port/src/app' ':!port/src/platform' ':!port/src/main.cpp' |
    grep -v -E "gfx::($types)\(")
if [ -n "$hits" ]; then
    echo "$hits"
    echo "game code calling the renderer directly"
    exit 1
fi
echo "boundary clean"
