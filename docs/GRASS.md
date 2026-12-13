# Ground grass

Real grass on the towns' grassy ground and the story's grassy scenes, grown on the GPU round the camera each frame, as Ghost of Tsushima grows its grass: thin solid blades
near the player, crossed cards of a grass picture further out, swaying in the wind (docs/WIND.md) and pressed aside by bodies and swings,
thinning at the verges; and the dirt paths over it drawn with depth and soft edges. Only for show: nothing in the game reads it. Code: Noktus's `RenderGroundMap`, `RunTrail`, `RunGrass` and `grass.comp`, `trail.comp`,
`ground_map.vert`/`.frag` (`src/vulkan`); Chronicle's `world/grass`, `world/bending` and the host's marking of the ground.

## Where it grows

Chronicle marks the map's own draws of the ground pass outdoors (`MeshDraw::grass_height`, the town's height from the document below);
Noktus draws them from straight above into a ground map round the camera: each texel's colour as the screen would take it before light, the
grass's height, and the height of the ground. Only surfaces within about 30 degrees of level count, so walls, roofs' slopes and rock faces leave
what's under them showing; a cutout's clear texels (the dirt laid over the grass) keep grass off.

Grass grows where the ground's colour is grass's: green to yellow-green (hue 55 to 175 degrees), enough colour, and greener than red, so dirt,
sand, rock and wood stay bare. Each blade decides from the colour where it stands, between the texels, so a path's edge is a line. Where the
ground's height jumps more than 0.4 m within a texel (a cliff's edge, a ledge) nothing grows.

Three levels of the map, drawn again every tick (the game draws only the map's pieces in view, so ground just turned into view has its grass at
once):

| Level | Across | Texel | Grows |
|---|---|---|---|
| Near | 256 m | 25 cm | a clump of 12 thin blades a texel |
| Beneath | 256 m | 25 cm | the same, from the highest ground at least 2 m under the near level's: under arches, bridges, overhangs |
| Far | 512 m | 1 m | clumps of two crossed cards of the grass picture |

## Near and far

- Within the full distance of the player (Grass Distance: Near 40 m, Medium 60 m, Far 80 m; the owner, 2026-12-08: blades popping in close
  showed where grass is sparse) all the thin blades stand, however the camera moves; past 8 m from the camera a clump keeps fewer, each
  wider, too thin for one to be seen going, and never narrower than two pixels: a sliver of a pixel costs a whole 2x2 block of the GPU's
  shading for little drawn.
- Over the 24 m beyond it, the blades leave one by one and the far cards come in, their blades dissolving one by one (each blade of the grass
  picture has its own alpha; the clump's vertices' alpha is the cut-off).
- The cards thin with the camera's distance as the square of it, each wider by its root, so the field is as thick to see; they sink away at
  the far reach (Near 120 m, Medium and Far 250 m), where the fog takes over.
- Without a player the same holds round the camera at 11 m. Georama grows none for now (`world::grass::HeightHere`): from its view it
  doesn't look right yet.

Every blade's place, height, turn and lean come from a hash of where it is in the world, so the grass stays put as the maps follow the camera.
A thin blade is written as a 48-byte record (its foot, width, side, colour, and its bent middle and tip, now and the frame before, as halves),
which the screen's vertex shader builds its five corners from (`mesh.vert`'s PULLED), as Ghost of Tsushima draws its grass.
Thin blades are dark at their foot, the ground's colour at their middle, lighter and yellower at their tip; the cards' picture (`GrassPicture`,
56 thin curved blades, made in code: the project's own) the same. Both are drawn as any lit surface of the scene, lit as leaves (foliage), in
the ground's own light, with a soft sheen of the scene's directional lights' highlights (the sun's; a quarter of a leaf's, rough:
`kGrassSpecular`, `kGrassRoughness`, as a leaf's washed them white at a grazing look), in the blades' own colour as much as the light's and
rising little at a glancing look, as the leaves' do (a low sun's, else, read as a pale sheen of the sky's colour), with motion vectors from
where the frame before drew each blade.

## Paths

A path's ground laid over the grass (the roads placed in Georama, Norune's dirt: flat cutouts with ragged hard edges, a little above the
ground) is drawn as a layer of earth on the ground under it, with a soft edge where the grass grows round it, in place of the game's hard
cut. The pictures that are paths' ground are listed in the document below; as one loads, the game works out its path map from it
(`render::MakePathMap`): how high its earth stands (its bank's foot, 45% of its top, at its edge, rising over 4% of the picture to its top
inside, its stones and ruts, the picture's brightness less a wide blur of it, raising and lowering the top) and how far inside its edge
each texel is. With its draws Noktus gets the map (`MeshDraw::path_map`), and:

- **On the ground:** the road's flat piece isn't drawn where it lies but where the ground under it is (`draw2d.frag`'s `PathProject`,
  its `PROJECT` variant): each of its pixels reads the scene's depth there, finds the ground the eye sees along its own ray and takes the
  road's picture at that point of it, as a decal. It's tested against no depth (it finds the ground itself), so it follows the ground's
  rises and dips and no edge of it shows above the ground. It's drawn right after the ground pass's own draws (the town's ground and the
  parts placed on it), before the grass, characters and everything else (`OrderPlan`), so it isn't laid over feet or blades. Where what
  the depth holds lies more than 40 cm from the piece, or faces more than about 53° away from it (a wall, a fence post's side), it isn't
  drawn; a placed part's nearly level face within that reach over the road's picture (a doorstep, a low step, a bridge's deck level with
  the road) takes the road's picture too. Its pixels are the piece's own, so where the ground dips well below the piece, a strip of road just
  beyond the piece's near edge, which the piece doesn't cover on the screen, isn't drawn. The roads drawn one after another read the
  depth in one go; they take no motion of their own for the anti-aliasing. Their light (shadows, lamps, fog) is worked out where the
  piece lies, which is within 40 cm of the ground it's drawn on.
- **Thickness:** the earth is seen by parallax (`PathParallax`): its top at the ground's level, its bank's foot 4.4 cm below it, where
  the eye's ray meets it, its ruts lying lower. Its bank is shaded by its height (`PathShade`): its foot in its own shadow, a light lip
  where it tops out near its edge. The ground itself doesn't move, so feet and shadows stay as the game placed them; the parallax fades as the ground turns edge on to the camera. In
  linear light (the default) only: its place in the eye's space comes through the lit scene's projection. It's lit in linear light as
  the ground round it.
- **A soft edge:** the dirt's edge moved inwards by a noise at its picture's uvs and softened, the grass's ground showing through it: drawn
  blended over the ground (a decal writing no depth) rather than cut. Never outwards, past the picture's own edge, whose clear texels hold
  no dirt's colour.
- **Where the grass stops:** the ground map takes the dirt where it covers at least half, the same line, so the grass meets the soft edge.

With the Grass row off, or where no grass grows, the dirt is drawn as the game drew it.

Wise Owl Forest's paths are painted into its ground instead: each map cell's grassy faces (`d02b05`) and its dirt's (`d02b06`) meet along
the cell's polygon edges, straight lines on a grid. As a cell is built (`visualvu1.cpp`), each picture is laid a band over its neighbour
across such an edge (`AddGroundTransition`), and Noktus draws the band whole up to a line that wanders (`MeshDraw::edge_noise`,
`path.glsl`'s `EdgeCoverage`), not as a fade:

- **The line:** a value noise where the band lies in the world (a lattice of 20 units, a cell being 160, and a weaker one a third of
  that) moves it up to 80% of the band's 14 units either way. The grass's band reaches where the noise is high and the dirt's where it's
  low, the same noise for both, so the two meet on one ragged line in tongues of grass and dirt. Each band's brighter texels (blades,
  stones) reach a little further.
- **Flat ground only:** a band takes its neighbour's picture by x and z, which up a slope would stretch into streaks, so a band lying on
  a face steeper than about 18° keeps the game's short half-opacity fade. At a ledge's foot, the most of them, the bank's grass reaches
  over the floor raggedly and the floor's dirt fades a little way up the bank.
- **Thin triangles:** a band narrower than 14 units (on a triangle under about 31 units across) ends where a whole one would be that
  far across, so the line reaches as far from the edge all along it, as far as the band is wide.
- **The cells' edges:** where two cells' soil pictures differ, a shared soil picture washes over the edge (`AddGroundBorderBand`), 4
  units wide at most 60% at the edge, on the dirt's and soil's faces only: the grass's picture tiles (`MakeGroundPeriodic`), and a band of
  soil along every cell's edge drew the grid across the grass in dark lines.

Wherever grass meets ground that isn't grass (a path's dirt, sand, bare earth), the verge thins: looking half a metre away from each texel,
four ways (a texel away on the far level), up to 55% of the blades are left out and the rest are up to 35% shorter, the more of that ground there is, and thin blades lean out over it by
up to 70% of their height.

## Wind and bending

Each blade bends with the scene's wind (`Renderer::SetWind`): its mean from Chronicle, the gusts Noktus's own gust field (docs/WIND.md), a
tenth under the shelter map's cover, and a flutter of its own.

What presses it aside is given each tick (`Renderer::AddPush`, Chronicle's `world::bending`): the player, the villagers standing in a town and
the monsters on a floor as bodies (capsules from their feet up), and every live hit (`NowColData`: a sword's swing, a claw, a shot) as the
combat framework sweeps it. A map 32 m across round the player (`trail.comp`, 12.5 cm texels) keeps how far and which way the grass leans:
each tick moved with the player, eased back (a time constant of 0.6 s: it springs up over a second or two), and the pushes stamped in, each
pressing only the grass it reaches over the ground (a swing over the grass leaves it standing).

## The document

`gameplay/visuals/grass.json`, kind `grass` (schema `tools/datapacks/schema/grass.schema.json`): how tall the grass grows in each town, in metres,
0 none. A town left out grows it 0.25 m tall. A pack replaces it whole. The game ships Norune 0.25, Matataki 0.3, Queens 0.2, Muska Lacka
0.15, and none in Yellow Drops: it's on the moon.

`scenes`, a town's sub-maps that grow it, each by its folder under `gedit` (`s01`), as tall; one left out grows none. The game ships the
tree house (`s01`, `s47`) and the Treant's grove (`s03`) 0.25, Muska Lacka's desert scene (`s17`) 0.15, the hillside road (`s41`) and the
temple's courtyard (`s50`) 0.25. A scene grows it outdoors only, as a town does: not in its interiors.

`dungeons`, the dungeons that grow it on their floors, as tall; one left out grows none, and the game ships none. A dungeon's floors are
lit as indoors and some are drawn blended (Wise Owl Forest's, which the game blends): there the grass grows under any light and on a floor
drawn blended (`MeshDraw::grass_when_blended`), though not on its bands where one ground reaches over another, so it ends at the floor's
own edges. Its ground map takes nothing over a ceiling 6 m above the player's feet (`Renderer::SetGrassCeiling`, `world::grass::CeilingHere`),
as a canopy, seen from above, would hide the floors under it. And `paths`, the pictures that are paths' ground (above), each by its first level's path
without its extension, as export-png and packs name pictures: the game ships Norune's six dirt patches.

```json
{"schema_version": 2, "kind": "grass", "towns": [{"town": "vanilla:matataki", "height": 0.3}],
 "paths": ["textures/gedit/e01/e01b01_img-a8548cbda15461d4_23"]}
```

The data's own copy is made as it's set up: data set up before a change to the document keeps the old one until it's set up again.

Interiors grow none.

## Options

Display: **Grass** (On, Off) and **Grass Distance** (Near, Medium, Far); both set by the Quality presets: Low off and near, Medium and High
medium, Ultra far. A `config.json` saved before grass takes the preset its other rows match.

## Checking it

- `DC_GRASS=1` or `0` over the Grass row.
- `DC_GRASS_TRACE=1`: every 300 frames the most card clumps and thin blades a frame made.

Measured 2026-12-07 on the RTX 3070 at 1080p in Matataki's field (SMAA): about 21,500 thin blades and 3,200 card clumps, about 0.55 ms of
GPU (the maps and the compute about 0.1, the blades' drawing the rest, nearly all of it their pixels' shading: with no pixels, their drawing
costs about 0.15). Before records and the thinning from 8 m, 52,000 blades took 1.15 ms. With the blades twice as far and the near maps twice
as wide (2026-12-08), about 27,000 thin blades, the frame about 0.6 ms more of GPU there (the maps' drawing and shadows most of it). Blades
past the shelter map's 32 m round the camera sway as in the open, under a roof or not. Thin blades want TAA or a sharp anti-aliasing: SMAA
can't smooth what's thinner than a pixel.
