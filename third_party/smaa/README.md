# SMAA

The reference implementation of SMAA by Jorge Jimenez, Jose I. Echevarria, Belen Masia, Fernando Navarro and Diego Gutierrez, from
https://github.com/iryoku/smaa at commit 71c806a838bdd7d517df19192a20f0c61b3ca29d (2013-11-06), under the MIT licence in `LICENSE.txt`.

`SMAA.hlsl`, `AreaTex.h` and `SearchTex.h` are as they are there, unchanged. Noktus's SMAA weights and blending passes include `SMAA.hlsl` through its
GLSL path (`src/vulkan/shaders/smaa_*.frag`), and its edge pass follows the reference's colour edge detection with a depth predication of its own.
