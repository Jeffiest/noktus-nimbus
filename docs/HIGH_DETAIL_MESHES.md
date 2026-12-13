# 3D Asset Replacement Standard: High Detail Meshes Pack

This document defines the technical, artistic, and pipeline standards for replacing legacy 2D billboards and low-poly 3D models with modern
PBR 3D assets in the **High Detail Meshes** pack (`port/datapacks/high_detail_meshes`). Apply these standards to **every** asset
replacement task to ensure visual cohesion with the existing procedural vegetation and stable runtime performance across a full-game
overhaul. How the pack's plants are made and drawn today is in [VEGETATION.md](VEGETATION.md); how pack models are read, in
[MODEL_FRAMEWORK.md](MODEL_FRAMEWORK.md).

---

## 1. Core Replacement Principles

* **The look first:** a replacement is a higher-resolution, higher-poly version of the original that keeps its look. **Never change the
  look for performance**: meet a budget with levels of detail and overdraw discipline (section 2), not by making the asset worse.
* **Art Direction (`paint.painterly`):** Every replacement texture must be a high-resolution complement to Dark Cloud's art, never a flat
  gradient. Paint surfaces with broad lighter/warmer and darker/cooler patches, middle mottling, and fine surface grain.
* **The game's colours, dark and moody:** match the original asset's mean colour (the generator scales a picture in linear light to the
  original's opaque texels' mean, `generate.py`'s `GAME_LEAF_MEAN`), preserving painted variation. Bright reads as out of place. The
  game's own colours win over generic PBR albedo ranges: Wise Owl Forest's canopy averages sRGB (21, 48, 7).
* **The right thing, botanically and materially:** a replacement is what the original shows (moss, ivy, fern, palm; stone, timber).
* **Preserve Spatial & Gameplay Fidelity:** Every replacement asset must match the original asset's **pivot/origin point**,
  **world-space scale** (10 of the game's units to a metre), and **ground footprint** so it drops into existing scenes without floating,
  clipping, or breaking collision and placement grids.
* **Silhouette First, Detail in the Bake:** Spend polygons only where they define the outer silhouette or catch light at sharp angles.
  Aggressively simplify flat or gently curved surfaces and transfer fine detail (wood grain, cracks, bark, masonry) via baked normal and
  occlusion maps.
* **Respect the Instance Tax:** Always evaluate how many times an asset appears on screen simultaneously. Repeated modular props must stay
  strictly lean; unique focal landmarks can spend more triangles on silhouette fidelity. Noktus has no general instancing: each copy is a
  draw (a map piece's strands of a kind are merged into one).

---

## 2. Role-Based Polygon Budgets

All budgets are measured in **triangles** (post-triangulation). Never exceed the ceiling for an asset's role unless explicitly overridden
in a task brief. The bar every budget answers to: **a GTX 1060-class GPU playing at 1080p, 60 fps.**

| Asset Role | Typical Examples | `lod0` Target Budget (Triangles) | `lod1` Target | Rules |
| :--- | :--- | :--- | :--- | :--- |
| **Modular / Repeated Prop** | Fence segments, railings, chains, trims, tiles | **200 – 600 tris** | ~40–50% of `lod0` | Strict ceiling due to high instance counts per scene. |
| **Small / Background Prop** | Signposts, crates, bowls, shrubs, small decor | **100 – 1,000 tris** | ~30–50% of `lod0` | Rely on baked normal maps for surface detail. |
| **Medium Environment Asset** | Standard trees, boulders, furniture, structures | **1,000 – 3,000 tris** | ~30–40% of `lod0` | Spend tris on primary silhouette (trunks, major branches, structural planes). |
| **Hero / Focal Asset** | Unique landmarks, centerpieces, architectural focal points | **3,000 – 10,000 tris** | ~30–40% of `lod0` | Higher silhouette fidelity where camera framing lingers. |
| **Foliage / Alpha Cards** | Leaves, hanging moss, grass clumps | **50 – 400 tris per cluster** | Optional | Use tight alpha-cutout geometry to minimize transparent overdraw; bleed color under clear texels for clean mipmaps. |

The pack's plants today, for reference: a tree crown about 2,900 at `lod0` (leaves and limbs, on the game's own trunk) and 1,000 at
`lod1`; an ivy patch about 220 a card; vines a 4-to-6-sided stem tube with leaves along it.

### Overdraw before triangles

A plant's cost is mostly pixels, not triangles: cut-out leaves stacked deep each ran the full foliage lighting, and their shadows pay
again (Wise Owl Forest's plants: about 3 ms over the game's own cards on an RTX 3070 at 1080p, 0.9 ms of it shadows, on 2026-12-12). Fewer,
larger cards of painted clusters (the canopy, the ivy) and Noktus's depth pre-pass for foliage (each pixel lit once,
[MODEL_FRAMEWORK.md](MODEL_FRAMEWORK.md)) brought that to about 0.2 ms; what's left is mostly the cards' area in the sun's shadows.
A plant wholly off the screen isn't drawn there (docs/PERFORMANCE.md, "Plants off the screen"), though it still casts.

* **Cards hug their leaves, where it pays:** a leaf card can be a convex outline of up to 8 vertices cut round its opaque texels
  (`tools/vegetation/vegetation/trim.py`, a kind's `'trim'`) rather than a quad. Measured on 2026-12-12 (RTX 3070, 1080p) it doesn't yet:
  the pack's cards cut so covered 61% to 73% of their quads and saved about 0.1 ms of Wise Owl Forest's ground pass, but their tripled
  triangles cost 0.25 ms in the sun's shadows, which draw each plant into several cascades. Since the depth pre-pass a card's clear part
  costs only its alpha test on the screen; the generator's cards stay quads until plants cast from their far level; then measure again.
* **Leaves as clusters, not single leaves:** a card of painted leaves, or a strip for a frond or a blade. Solid geometry where it does
  better and stays cheap: grass blades, fronds and broad leaves as strips, stems as tubes.
* **Cut-outs, never blended:** glTF `alphaMode` `MASK`, `alphaCutoff` 0.5. Noktus keeps a cut-out's coverage in its smaller mip levels;
  there's no alpha-to-coverage (Noktus doesn't use MSAA).

---

## 3. Source-Specific Conversion Rules

### A. Converting 2D Billboards to 3D Models
1. **Analyze the Original Texture:** Extract exact width, height, proportions, color palette, and silhouette from the legacy billboard sprite.
2. **Extrapolate True 3D Depth:** Build a cohesive 360-degree model that reads cleanly from all camera angles—never just an extruded flat cutout.
3. **Lock World-Space Orientation (Disable Camera Rotation):** Replacement models **must no longer rotate with the camera**. Ensure the stand-in renders using fixed frame orientation (`render::StandInMatrixScope`) and strip/disable any legacy billboard flags or camera-facing transforms so the 3D object remains strictly locked in world space.
4. **Match Grounding:** Align the base of the new 3D mesh to the exact ground plane of the original billboard pivot.
5. **Lie on what it grew on:** something on a trunk or a wall follows it, not the flat card (the ivy's `wraps` marker bends it round
   the trunk).

### B. Upgrading Legacy Low-Poly Models
1. **Use the Original as a Reference Cage:** Import the legacy mesh as a locked reference layer to match overall silhouette, proportions, and attachment/snap points.
2. **Preserve Structural Seams:** For modular or tiled assets, keep end-cap vertices and connection dimensions identical so sections tile cleanly without gaps.
3. **Maintain Rigging/Hierarchy (If Applicable):** Preserve any required nodes, markers, or attachment transforms. A skinned mesh may
   weigh up to 8 joints a vertex; Noktus blends up to two shape keys at a time.

---

## 4. Engine & glTF Format Requirements

* **Format & Orientation:** Export as **glTF 2.0** (`+y` up) from the pack's data root, pictures as PNG (the converter bakes them to
  KTX2, lossless).
* **No compression extensions:** the game's glTF reader enables none (no `KHR_mesh_quantization`, `EXT_meshopt_compression`,
  `KHR_texture_basisu`): plain float attributes and PNG pictures.
* **Required Nodes:** Include `lod0` at minimum, and `lod1` for assets viewed at distance (e.g., Georama view). Follow existing marker conventions where applicable (`lobe`, `hub`, `leaves`, `hangs`, `strand_sway`, `thin`, `wraps`).
* **Vertex colour (`COLOR_0`):** a plant's per-leaf or per-frond shade, also its sway phase; vertex occlusion for strip plants.
* **PBR Material Model:** Use glTF's metallic-roughness model:
  * **Albedo / Base Color** (painted with `paint.painterly` variation; color bled under transparent texels for cutouts; mild painted
    shading where one leaf lies under another is allowed, the sun's shadow map being too coarse for it).
  * **Tangent-Space Normal Map** (for surface detail; +Y up, glTF's convention).
  * **One material picture for occlusion, roughness and thickness:** red ambient occlusion, green roughness, **blue the leaf's thickness**
    for foliage (how little light passes through it), as both the material's `occlusionTexture` and its `metallicRoughnessTexture`.
    **`metallicFactor` 0**: Noktus draws no metal, and glTF tools would read the thickness as metal.
  * **Ambient Occlusion** baked from self-shadowing geometry; leafy plants always have it.
  * **Foliage:** `extras.foliage` true, `KHR_materials_diffuse_transmission` for light through the leaf.

---

## 5. Mandatory 5-Stage Asset Pipeline

Execute these stages in **exact order** for every modelled asset (headless Blender scripts and the like). Always complete retopology
*before* UV unwrapping and baking. The procedural generator (`tools/vegetation`) builds its plants at their budget directly, paints their
maps from height and bakes their occlusion on the result: for it, stages 1 to 4 are one step, and stage 5 still applies.

### Stage 1: High-Poly Source
* Model, sculpt, or procedurally generate the high-detail source mesh with full surface geometry (bevels, wood grain, bark ridges, wear, organic curves).

### Stage 2: Retopology & Simplification
Run headlessly via Blender (`blender --background --python`), Instant Meshes CLI, or PyMeshLab:
* **Organic Assets** *(trees, foliage, rocks, moss, terrain features)*:
  * Use **QuadriFlow** (`bpy.ops.object.quadriflow_remesh`) or **Instant Meshes** for clean, curvature-aligned quad topology at the target triangle budget.
* **Hard-Surface & Modular Props** *(fences, wood planks, metal chains, architecture)*:
  * Use **Planar / Collapse Decimate** or **PyMeshLab Quadric Edge Collapse** to preserve crisp edges, flat planes, and clean bevels without wasting polygons.
* **Shading Hygiene:** Apply smooth shading with sharp edges/weighted normals (or crease-angle splits) on hard-surface transitions to prevent shading distortion on thin or flat geometry.

### Stage 3: UV Unwrapping
* Generate clean, non-overlapping UVs on the low-poly mesh with consistent texel density.
* Place seams along natural hard edges, occluded undersides, or structural joints, and align UV islands to directional grain.

### Stage 4: PBR Material & Map Baking
* Bake **Tangent-Space Normal**, **Ambient Occlusion**, and **Roughness** maps from the High-Poly source onto the Low-Poly target (e.g., via headless Blender Cycles or the project's occlusion baker).
* Verify there are no ray-casting cage errors, inverted normals, or seam artifacts.

### Stage 5: Automated Topology QA & Export Optimization
Before finalizing any asset, run an automated Blender `bmesh` validation pass and export optimizer:
* **Geometry Integrity:** Zero non-manifold edges, zero internal/hidden faces, zero duplicate/loose vertices, zero degenerate/zero-area
  faces. Cards, strips and tubes' open ends are open by design: for them, only the last three.
* **Normal Consistency:** All face normals recalculated outward (`Recalculate Outside`).
* **Budget Enforcement:** Verify final triangulated `lod0` and `lod1` counts are **at or below** the role's budget ceiling. Reject and re-optimize automatically if over budget.
* **Runtime Optimization:** Reorder each mesh for vertex cache locality and overdraw. The generator does it as it writes each mesh
  (`tools/vegetation/vegetation/optimise.py`: Forsyth's linear-speed vertex cache order, meshoptimizer's method, kept only where it misses
  the cache less than the generator's own ring-by-ring order, then vertices numbered in the order they're first used); `qa.py` reports each
  model's cache misses a triangle (a leaf card's 2.0 is its least, its four corners shared with no other). Not `gltfpack`'s quantization
  or compression, which the game can't read (section 4). (Cut-out leaves discard in the shader, which keeps most GPUs from rejecting hidden
  pixels early, so the overdraw order pays only once foliage has a depth pre-pass.)
* **Blender's check:** `blender --background --factory-startup --python tools/vegetation/blender_qa.py` imports each model as Blender reads
  it and checks each mesh with bmesh: no loose vertices, no faces of no area, no face twice; a closed prop (the chain's links, a log with
  its cut ends) welded at its seams has every edge shared by two faces and every face facing outwards. Cards, strips and open tubes are
  open by design. Run with Blender 3.4 on 2026-12-12: every model passes.
* **The pack's check:** `python3 tools/vegetation/qa.py` reports each model's levels against its role's budget, its cache misses, degenerate triangles,
  its materials (`metallicFactor` 0, foliage `MASK` at 0.5) and the forest's leaf colours against the game's; it exits 1 on a failure.
  The generator drops triangles of no area as it writes a mesh.

---

## 6. Agent Execution & Reporting Protocol

1. **Pre-Flight Declaration:** Before modeling an asset, state:
   * Source type (`2D Billboard` or `Legacy Low-Poly`)
   * Assigned Asset Role & `lod0` / `lod1` Triangle Budget ceiling
   * Original reference dimensions and pivot position
2. **Post-Build QA Report:** After completing each asset, output a concise verification block before moving on:
   * **Final Triangle Count:** `lod0: [count] / [budget]`, `lod1: [count] / [budget]` (Pass/Fail)
   * **Topology Checks:** Manifold `[Pass/Fail]`, Outward Normals `[Pass/Fail]`, Degenerate Faces `[0]`
   * **UV & PBR Maps:** List generated maps, resolution, and confirmation of `paint.painterly` style
   * **Colour:** the asset's mean against the original's
   * **In the game:** a side-by-side against the original, and its frame time where it appears
