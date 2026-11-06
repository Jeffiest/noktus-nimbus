#!/bin/bash
# Fails if Chronicle's game code calls the renderer directly, past the seam in port/src/render, or names its types other than through render/types.hpp.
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
# Game code names the renderer's types through render/types.hpp, so that changing renderer doesn't touch it.
named=$(git grep -n --untracked -E '\bgfx::[A-Za-z_]|include "gfx/' -- 'port/src/*.cpp' 'port/src/*.hpp' ':!port/src/tests' ':!port/src/render' ':!port/src/app' ':!port/src/platform' ':!port/src/main.cpp')
if [ -n "$named" ]; then
    echo "$named"
    echo "game code naming the renderer's own types"
    exit 1
fi
echo "boundary clean"
