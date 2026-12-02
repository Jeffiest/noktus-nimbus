# Surface detail

The world's surfaces (towns, their interiors and Georama parts, the dungeons' parts) are drawn with a normal map and an occlusion map
worked out from their own textures, so painted boards, stones and plaster catch the light as relief and their creases take less of the
ambient light. The owner chose this on 2026-12-01 over AmbientCG's surfaces after a side-by-side on Norune (docs/DECISIONS.md, "Surface
detail"). Characters, monsters, items, effects, skies and menus have none.

## Baked by the converter

The model stage notes every picture a world model's material uses (`WorldModel` in `convert/surface_detail.hpp`: under `gedit/`,
`dun/mpd_pack/` or a dungeon's own `dun/d0N/`, never in a character pack, a `chara` folder, an effect or a cursor), and every picture of the
same texture name in the model's area, as a house's sets for the times of day the game swaps (`i01h01e`, `m`, `n`). After publishing the
models it bakes, for each:

- **Height:** the picture's brightness, less a wide blur of it (sigma 6 texels: the painted light and shadow), blurred narrowly (0.6).
- **Normal map:** the height's slopes, steepened sixfold, as each texel's normal, green down the picture (DirectX's). BC5: red and green,
  one byte a texel; the shader works blue out from them.
- **Occlusion map:** where the height lies more than 0.02 below its surroundings' (a blur of 2 texels), the ambient taken down by four
  times the depth past that, to no less than 40%: only creases, 97% of the ambient kept on average, a tenth of the texels losing more than
  10% (without the 0.02, 94% and a fifth: the whole surface darkened). BC4, one channel.
- **Levels:** each map's own, down to one texel, each texel below the mean of the two by two above it (a normal made unit again).

Each level is a KTX2 of its own beside the picture's (`<first level>_n.ktx2`, `_n1.ktx2`, ...; `_o.ktx2`, ...), at zstd 9, and the
texture document's picture names them: `"normal": {"levels": [...]}`, `"occlusion": {"levels": [...]}`. export-png writes them as PNG
like any level (a normal map with its blue, an occlusion map grey). One bake serves every picture of a texture's name in its area, so a
house's sets for the times of day share their maps ("../" naming another set's folder). On the PAL disc: 2,572 pictures from 1,469 bakes,
174 MB, in about 42 s on 16 threads (2026-12-01).

## Drawn by the game

A texture's maps go with it: its document names them as it loads (`PortDecodedTexture::surface_maps`), and they're read into Noktus as
the texture is made, while the scene loads (`NoktusTextureSurfaceMaps`), shared by every texture of the same bake and gone with the last of
them. A lit strip's draw hands Noktus its texture's maps (`render/surface_detail.hpp`, `noktus::MeshDraw::detail_normal`,
`detail_occlusion`). With surface detail off as a texture is made, its maps are read the first time it's drawn with it on. Noktus tilts the
surface's light by the normal map at strength 0.5, its tangent frame taken from the triangle's place and uvs across the screen (no tangents
stored), and takes the ambient down by the occlusion map, in the game's lighting and in linear light alike. BC4 and BC5 are drawn as they
are where the GPU has BC formats; elsewhere Noktus unpacks them as they come.

Options, Quality, **Surface Detail** turns it on or off (`video.surface_detail`, on by default, not one of the Quality presets'), at once.
`DC_SURFACE_DETAIL=0` turns it off whatever the Options say, for comparing. Data set up before it has no maps, and draws as before.

## Packs

A pack's picture at a map's first level's path, as a PNG or an RGBA KTX2 (`<picture>_n.png`, `<picture>_o.png`), replaces that map,
at any size: its levels are made as it loads. A normal map's blue isn't read: red is +u, green +v (down the picture), 128 flat.

The maps follow the picture names the data gives, not a pack's pictures: a pack that repaints a world texture keeps the maps baked from
the game's art, so a repaint with different relief wants its own maps beside it. Where the sets of a picture share one bake, its maps lie
in one set's folder (the first level's path, as export-png names it), and a map put there replaces it for every set.

## Measured

On the release build at 1080p on the RTX 3070 (the prototype's maps, 2026-12-01): Norune by day 2.16 to 2.20 ms a frame, the Mayor's hill
2.83 to 2.92, a house's interior 1.89 to 1.94.
