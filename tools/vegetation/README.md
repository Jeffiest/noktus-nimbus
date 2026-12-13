# Vegetation generators

Make the High Detail Meshes pack's plants and props (docs/VEGETATION.md): every picture and model from parameters and seeds, the same files each run,
but for the few pictures taken from a photographed surface under CC0, in `sources/` (each folder's `SOURCE.md` says where from).

```sh
python3 tools/vegetation/generate.py                   # into port/datapacks/high_detail_meshes
python3 tools/vegetation/generate.py --gallery DIR     # and a preview of each plant into DIR
python3 tools/vegetation/generate.py --match-colours   # only scale the leaf pictures to the game's colours (GAME_LEAF_MEAN, GAME_LEAF_PLACES)
python3 tools/vegetation/qa.py                         # check the pack against docs/HIGH_DETAIL_MESHES.md
blender --background --factory-startup --python tools/vegetation/blender_qa.py   # and each mesh's topology, in Blender
```

Needs Python 3.10+, numpy and Pillow.

| File | What |
|---|---|
| `generate.py` | The kinds and their seeds; writes each kind's glTF, buffer and pictures. |
| `vegetation/paint.py` | Pictures: leaf clusters (`Leaves`) and bark (`Bark`), as base colour, a normal map (glTF's, green up) and occlusion-roughness-metal; `painterly`, the painted variation every picture's colour is given (seamless for bark). |
| `vegetation/tree.py` | A crown (`Crown`): lobes (rounded, or a cone), leaf cards, limbs; level 0 and level 1. The broad-leaved trees' and the shrubs' alike. |
| `vegetation/palm.py` | Palms, ferns and rosettes: fronds (`Frond`, a fern's divided twice: pinnae of pinnules), blades (`Blade`) and broad leaves (`BroadLeaf`, veined to its areoles) painted, a crown of fronds from its hub (`PalmCrown`: a palm's, or a fern's on the ground), a rosette of blades or leaves (`Rosette`), each frond or blade its own shade. |
| `vegetation/canopy.py` | The forest's canopy overhead as a higher-resolution version of the game's round cards: a rounded, lumpy mass of leaf clusters the card's size with depth either side of its plane (`CanopyPatch`). |
| `vegetation/strand.py` | Strands and ivy as higher-resolution versions of the game's cards: a garland of hanging Spanish moss with moss growing on its stem (`HangingMoss`, its tresses painted by `paint_moss_tress`; its model's `hangs` marker hangs them straight down), a leafy vine (`Spray`), a twisted vine (`TwistedVine`), an ivy patch (`IvyPatch`) and its leaves' picture, four shapes two by two (`paint_ivy_leaves`). |
| `vegetation/occlusion.py` | Ambient occlusion baked into a plant's vertices: rays up through the sky against its own leaves, a leaf counted where its picture is solid (every generated plant's; a crown's cast about each leaf's normal, its leaves letting some light through, the darker of it and the crown's own estimate of a leaf's depth). Every leafy painter writes the leaf's thickness into its material map's blue (`paint.THIN`, `VEINED`, `WOODY`). |
| `vegetation/mesh.py` | The meshes' attributes: wind weights in the second uv set, occlusion as `_OCCLUSION`; triangles of no area dropped as written. |
| `vegetation/trim.py` | Leaf cards cut to their leaves: a convex outline of up to 8 vertices round a cell's opaque texels, for a kind with `'trim'` (none yet: docs/HIGH_DETAIL_MESHES.md, "Overdraw before triangles"). |
| `qa.py` | The pack checked against docs/HIGH_DETAIL_MESHES.md: budgets by role, degenerate triangles, materials, the forest's colours. |
| `vegetation/photo.py` | A photographed surface's maps from `sources/` (colour, OpenGL normal, occlusion-roughness-metal) as a picture set: the palms' trunks' bark. |
| `vegetation/gltf.py` | glTF 2.0 out, metallic-roughness materials, each level a node (`lod0`, `lod1`). |
| `vegetation/preview.py` | A plain CPU drawing of a plant for the gallery; the game draws them with Noktus's own light. |
