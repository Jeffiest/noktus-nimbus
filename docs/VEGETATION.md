# Generated vegetation

Plants made by the game's own generators (`tools/vegetation`), drawn in place of the game's flat cutout cards: high-resolution complements to
Dark Cloud's art, every picture painted with the variation its own textures have (`paint.painterly`: broad patches lighter and warmer or
darker and cooler, a middle mottling and a fine grain, never a flat gradient; the owner, 2026-12-08). The generators paint every
leaf and piece of bark and build every model from parameters and seeds, so the results are this project's art; only where they stand is the
game's, worked out from its maps as they load. They come in the **High Detail Meshes** pack (`port/datapacks/high_detail_meshes`, on
by default since 2026-12-09, the owner's choice; named Generated Vegetation, `generated_vegetation`, until 2026-12-10, when the owner
renamed it for the models beyond plants it is to hold), whose `gameplay/visuals/vegetation.json` says which of the game's pictures are what plants.

Options, Display, **High Detail Meshes** switches between them at once: On (the default) draws the pack's plants, Off the game's own
flat cards in their place (`video.high_detail_meshes`, which older files' `video.vegetation` reads as; the plants stay made, so switching
back costs nothing). The grass has its own rows on Quality. With no pack's `vegetation.json` read (the pack off in the launcher's Mods
page), the row shows Pack Off and can't be changed (the options framework's `Row::unavailable`).

## Tree crowns

Norune's trees are a trunk with a crown of flat cards showing one of three crowns on one atlas: a large one, and two small ones that the
trees' other levels of detail show; Queens' and Muska Lacka's palms a trunk with a crown of frond cards, Muska Lacka's spiky plants a
star of cards on the ground, and Wise Owl Forest's ferns, broad-leaved plants and the bushes along its ledges crossed cards on the ground.
With the pack on, each is drawn with a generated crown instead, at every level of detail:

- **Found as a piece of the map is built** (`game::crowns::Find`, from `CVisualVu1`'s build): its triangles on a rule's picture whose
  every corner lies within one of that picture's rules' regions (a few texels' slack, the game's padding) are the crown's cards. They're
  moved into strips of their own, marked as stood in, and grouped into trees (cards whose boxes overlap, whichever crowns they show; two
  trees whose crowns touch are fitted as one), each tree the crown of the most of its cards. A model is read when the first piece
  showing its picture is built. A group of cards covering less than half the ground its box stands on, seen from above, is rows of
  plants meeting at their ends (Wise Owl Forest's bushes along a room's edges, all round it; an L of Matataki's hedges), not one plant
  filling the corner between them: its cards are gathered by where they stand on a grid of cells twice its height a side, a plant to a
  cell. A group of cards lower than an eighth of its width (a star laid on the ground) is no plant, and a group
  only of a rule marked `only_joining` (cards taken only where they join another rule's in one plant) neither: both stay the game's.
  Each plant's cards are a part of the visual's stand-in (`Draw3DStrip::stood_in_part`), so one it doesn't draw keeps the game's cards.
- **Fitted to each tree:** the crown model's box (each level's own, where its meshes stand) onto the tree's cards' box, so it stands where
  the game's crown stood, on the game's trunk, as wide and tall; a plant is at least half as deep as the less of its width the other way and
  twice its height (cards all in one upright plane say nothing of its depth: a crown or a palm comes out about as round as it's wide, a long
  low hedge no fatter than it's high). A clump (its cards spread no more than half as far again one way as the other) is scaled alike both
  ways across, keeping its own shape: crossed cards say how far a plant spreads, not that its leaves are wider one way; a row is fitted
  along it. A round plant (a model with the `leaves` marker) standing on one upright card, a tuft of one card, is as wide both ways as the
  card is across, whichever way the card faces (`Tree::flat_width`: the box alone would flatten one along an axis and shrink one turned 45
  degrees). A long, thin, low plant (a hedge, a row of bushes) is cut into lengths about one and a half times as long as it's deep or high,
  each a plant of its own, so its leaves keep their shape.
- **Grown from the game's own trunk** (`game::crowns::Connect`, once the tree's model is built): each piece of the model's trunk (its
  textured triangles that aren't cards, of any picture, in other frames or the crown's own) placed where it stands in the model, and
  given to the tree whose box its top stands under, where it rises into it from at least a quarter of the crown's height below its foot
  (a post beside a shrub on the ground doesn't) and is narrower than half the crown (a wall, a roof isn't). Its tips (`Tips`: its
  trunk's and branches' ends, each with the way it grows and how thick it is: the corners its own mesh has nothing joined above, a
  fork's branch as well as the trunk, and a flat card of a trunk, as the farther trees have, its top edge) are where the crown's limbs
  start: limbs branch from them into the generated crown's lobes (`GrowLimbs`, the model's `lobe` markers fitted with it), each lobe
  from the nearest point grown so far, a tip or a limb's end in another lobe, so the limbs fork from lobe to lobe through the crown,
  carrying on each branch's way, thinner at each fork, and stopping short of the lobes' middles inside the leaves; grown again into the
  next level's lobes as it's fitted, for Georama. Drawn in the game's own bark: the trunk's texture and the box of it the trunk's
  largest piece takes, a little inside it (round each limb across it, along at the trunk's density the way the trunk's bark runs up it,
  there and back within it), in the trunk's vertices' colour, so they meet as one, and so a pack replacing that texture changes the
  limbs too (`pack_model_draw::Extra` with the game's texture). A tree without a trunk found keeps the model's own limbs. Only the
  frames of a model being loaded (`LoadMDSFile`, `BeginModel` to `Connect`) are joined so. A crown that grows from a hub (its model's
  `hub` marker: a palm's fronds) is set with its hub on the highest tip of the tree's trunk (a trunk rule's part where there is one, else
  its largest piece: its trunk, not a cluster of fruit in its crown), each level moved so; with no trunk under it, it isn't one (the same picture's ground plants) and the plant
  keeps the game's cards. It sways from its hub, held on its trunk, its hanging fronds' tips the most.
- **Drawn with the piece** (`render::Draw3DStandIn`): while it draws, the piece's stood-in strips are left out and the crowns drawn at the
  piece's matrix, in its shadows too. Walking through the town, always at its nearest level; in Georama's view, a crown narrower than an
  eighth of its distance from the eye is drawn at its next level (`lod1`).
- **Lit as leaves:** the leaves' material is foliage (`extras.foliage`), its normal and occlusion maps read as the picture's surface detail
  (with the Surface Detail option on), the leaves' place in the crown darkening the sky's light on them (`_OCCLUSION`: baked by rays cast
  out over the hemisphere about each leaf's normal against the crown's own leaves where their picture is solid, each leaf a ray passes
  taking 60% of its light as a thin leaf lets the rest through; or the generator's estimate of how deep in the crown a leaf is where that
  is darker, its heart seen through its gaps). Its material map's blue is each texel's thickness (docs/MODEL_FRAMEWORK.md):
  a leaf's blade thin, its veins and midrib less so, a twig or a stalk thick, so light through the leaves and their glow against the sun
  come through the blades and not the twigs; every generated plant's leaves, fronds, blades, ivy and moss are painted so. A crown is a volume
  of leaves (`render::foliage::Volume`, Noktus's `MeshDraw::volume`), not a sheet: it stands in the screen's ambient occlusion's depth
  (other cutouts don't), its leaves shading each other between its lobes, and takes three fifths of that occlusion where other leaves take a
  third; its leaves' place in it darkens the sun's light on them by half as much as the sky's, the shade within a crown that the sun's
  shadow map is too coarse to cast (both with the Ambient Occlusion option on, as the leaves' own occlusion is). Looking through it into the
  sun, its sunlit rim glows, as any leaves do. The scene's directional lights' highlights (the sun's; lamps and fires make none) shine off
  its leaves, with the Surface Detail option on, at the roughness their material map holds (glTF's metallic-roughness model,
  docs/MODEL_FRAMEWORK.md), a sheen along a leaf, a glint where one faces the light: weaker than a smooth surface's, rising little at a
  grazing look, less in the picture's creases, and in the leaf's own colour as much as the light's. Each leaf is lit as the side of it the
  eye sees (its normal turned to the eye), so one seen from behind, lit from the eye's side, isn't taken for lit through.

`DC_CROWNS=0` draws the game's crowns with the pack on, for comparing; `DC_CROWNS_TRACE=1` logs each tree found.

Norune's crowns and shrubs reach the opening's Norune (`opdat/norn`, `norn2`, copies of its atlas) and its crowns the ending's hillside
road (`s41`, a smaller copy whose shrub differs, so it keeps the game's).

## Swaying

The crowns sway in the wind (docs/WIND.md), the grass's wind and gusts: each tree as its gust where it stands, now and the frame before,
as the grass takes them. A crown is bent from the height its trunk's lowest tip stands at (else its foot; a palm's, its hub), by the
square of how far up or down from there a part is, so it stays fixed where it leaves the game's trunk, which doesn't sway, and its top
(a palm's hanging frond tips) goes furthest: along the wind, 12% of the crown's height in the strongest wind; its parts flutter of
themselves, each at its own phase, by 2% of it at the top (`kSwayBend`, `kSwayFlutter`). The leaves and the limbs grown from the trunk
are bent by where they are, not by which mesh they're in, so they bend as one; only the leaves flutter, the limbs deep in them. Their
shadows sway with them. Still air, none; paused, they hold where they are (docs/WIND.md).

A plant of leaves as strips (its model's `leaves` marker: the palms' fronds, the agaves' blades, the forest's ferns and broad leaves)
moves leaf by leaf instead of fluttering by its parts, as leaves move (the owner, 2026-12-08: the large leaves wiggled rather than waved):
the whole plant bends as before, firm at its base, and each leaf moves of itself out of its face, firm at the thick base it grows from
and bending as one by the square of how far along it a point is, twisting a little about its length a moment before (by how far across
it), with a slight ripple running along it (`sway.glsl`'s `LeafMoved`), out of its face (its way from the plant's heart, the model's y
axis). Which leaf a point is on is told by its shade (its vertex colour, the same at every corner of a leaf and differing from leaf to
leaf: the generator gives every frond and blade one), so each leaf keeps one phase all over; how far along and across, its uvs (u across a
strip, v from its tip to its base, as the generator lays them).

The strands' and the canopy's leaves (an `each_card` model with a `strand_sway` marker) sway too, each of itself as a crown's leaf does,
firm at its base, bending, twisting a moment before and rippling, but out of its own face (its normal), there being no heart for a strand's
leaves to radiate from; its stems stay still, fixed to the trunks and lines the game's cards hang on, and only the leaves' draws sway
(their material foliage). How far: the marker's share of the piece's middle card length (a moss garland's and a leafy vine's 2%, a twisted
vine's 1.5%, ivy's and the canopy's 1.2%), by the wind and its gusts as the crowns'. Its leaves' picture may be an atlas (the marker's
size, its cells each way: ivy's and the canopy's 2): a leaf's base and tip are read within its cell (`Sway::strand_cells`,
`sway.glsl`'s `StrandSwayed`).

Chronicle says how a draw sways (`render::sway::Scope`, in the draw's own space: where from, how tall, how far, how much flutter) and
Noktus bends it (`MeshDraw::sway`): the gust where its base stands, from its gust field at the frame's wind time (`SwayFor`), into the
object's constants, and the vertex shader moves each vertex by it (`sway.glsl`, `mesh.vert`, `shadow.vert`), where it was the frame
before as it was then, for the anti-aliasing's motion. `DC_SWAY=0` holds them still, for comparing.

## The broad-leaved crown

`vegetation/broadleaf/crown.gltf`, made by `tools/vegetation/generate.py`:

- **Leaves:** four painted twigs (`paint.leaf_clusters`), each with a dozen or so ovate leaves on forking shoots, veined, folded along the
  midrib (the normal map), shading the leaves they cover (the occlusion map, and mildly their colour: the sun's shadow map is far too
  coarse to cast one leaf's shadow on the next); colour bled under the clear texels so mipmaps keep the leaves' colour. 1024 a side.
- **Crown:** a cloud of rounded lobes standing out from it, leaf cards over their surfaces with the twig rooted inwards. A card's normals
  are mostly its lobe's rounded shape, some the crown's and some its own facing, so light falls across the crown as over a cloud while
  neighbouring clusters catch it differently. Each card its own shade (`COLOR_0`, at most 1, multiplied as a model's vertex colours are,
  in the game's colour encoding: 0.7 darkens the light to about 0.46), lighter and yellower out on top, and each lobe its own tone, the
  higher ones lighter, for the crown's light and dark patches. Occlusion deeper in, lower down and in the creases between lobes; a tenth of
  the cards deep inside its upper part, dark, seen through its gaps. 1,000 cards (2,000 triangles) at `lod0`, 400 at `lod1`.
- **Limbs** (`lodN_limbs`, where the tree's own trunk isn't found): tapered from a root inside the crown's lower middle, up and then out
  to each lobe, a twig on into it, all within the leaves; in Norune's round trunks' bark (`BarkRelief`, the trunk prop's own relief and
  seed, so the same picture; matched to the trunk's colour, `LIMB_BARK_OF`), round each limb once and along it in its own girths.
- **Lobes:** each an empty node named `lobe`, its translation the lobe's middle and its scale its size, for limbs grown at run time.
- Leaves 2,000 triangles at `lod0`, 800 at `lod1`; its own limbs 880 and 240; limbs grown from a trunk 84 triangles a lobe (840 for its ten
  lobes). A tree may take up to 3,000.

The second uv set holds each vertex's wind weights (how far it sways with its branch, how much it flutters); the game sways the crown by
its shape instead ("Swaying", above), so these are for a pack's own use.

## The shrub

`vegetation/shrub/crown.gltf`, the same generator's shrub kind (`generate.py`): Norune's shrubs are small cones of leaves standing on the
ground, so its crown is a cone (`Crown.cone`: lobes drawn in towards the middle and smaller the higher they stand, a spire lobe on top, a
ring of lobes at its foot so its leaves reach the ground), of smaller, darker leaves (`Leaves` with its own colours and sizes), on thin
stems from the ground (no trunk of the game's: its own limbs). 992 triangles at `lod0` (under the smaller plants' 1,000), 368 at `lod1` (its limbs a side and a ring fewer there).

Matataki's hedges are rounder: the same generator's domes (no cone) in the game's own colours, `hedge` (its olive hedge bands, fitted
along them, thin as they're low), under 1,000 triangles (its yellow-olive cards over its eaves are moss: "Matataki's moss mats"; its
trees' dark leaves, a
`dark_bush` once, are its own crown: "Matataki's trees").
The shrubs' leaf pictures are 512 a side (the trees' 1,024).

## Palms and rosettes

`vegetation/palm/crown.gltf` and `vegetation/agave/crown.gltf`, made by `tools/vegetation/vegetation/palm.py`:

- **Palm:** a crown of feathered fronds (`paint_frond`: narrow leaflets angled up from a midrib both ways, shorter towards the tip, each one
  smooth shape round its own line, broad, its width reaching twice as far up and down the picture as across it, folded along its midvein) as
  folded strips (a shallow V, the leaflets angled up from the midrib), 18 to 22 of them arching out low from the hub all round, few of the
  later, younger ones standing up, each drooping well below the hub under its own weight (`PalmCrown`), each its own shade: a broad umbrella
  as the game's palms are (the owner's report of 2026-12-13: the first crowns read as small thin stars). Its `hub` marker at its origin,
  and a `spread` marker of 1.35: a model's box taken as that many times smaller about its middle when it's fitted, so the crown reaches
  that much past the game's cards each way (their wide cards fill their box to its edge, where a frond narrows to its tip). 600 triangles
  at `lod0`, 182 at `lod1`. Queens' and Muska Lacka's palms, Queens' harbour scenes' (`s33`, `s09`, their copies of its
  picture) and Muska Lacka's desert scene's (`s17`). Muska Lacka's palms stand close enough that their fronds reach into each other's: as
  cards whose boxes overlap, two or three palms were taken as one tree, fitted as one crown far too wide on one trunk. Its rules are
  `by_corners`: a palm's crown is its fronds joined at their corners (each palm's crown is one piece of 64 triangles meeting at its hub),
  and a curling frond under it (`only_joining`) joins the crown whose middle is nearest. Each crown's hub is set on its trunk's top
  (`Connect`): a trunk rule's tube where there is one (below), before a cluster of dates under the crown as large as the trunk.
- **Rosette** (the agave): stiff blades (`paint_blade`: pointed, a pale edge and a darker heart) as folded strips from its heart on the
  ground, the outer ones low and long, the inner near upright and shorter (`Rosette`), each its own shade. 740 triangles at `lod0`, 216 at
  `lod1`. Muska Lacka's spiky plants, its desert scene's (`s17`) too.

Their vertices' occlusion (`_OCCLUSION`) is baked from their own leaves (`vegetation/occlusion.py`): from each vertex, 64 rays up through the
sky's hemisphere, more overhead as the sky's light falls, against the plant's other triangles, a leaf counted only where its picture is solid (light
between leaflets gets by); the share that reach the sky, from 0.35 up. A leaf deep in a rosette's heart or under a palm's other fronds is
darker for it, one standing clear lit. The Wise Owl Forest's ferns and broad-leaved plants are baked so too.

## Wise Owl Forest's floor

Its plants are one atlas (`d02m01`'s, both its floors' sets, `d02i01`'s and the boss floor's `d02b01`, each again as the title's demo
loads it, from `rmdat`, and in the story's scenes there, the sub-maps `s44`, `s84` and `s97`, the boss's clearing `s46` and `s96`; a copy of
a picture under another name takes its own rules, and only where the copy matches, byte for byte here): with the same
generators, in the colours of the game's own pictures of them and in the shapes of the plants they replace, their leaves each a shade of
their own (`COLOR_0`, darker than painted, as the forest's cards are):

- **Fern** (`vegetation/fern/crown.gltf`): as the game's, a loose bunch of seven to nine broad fronds standing apart, each divided twice as
  a fern's frond is (`Frond.pinnules`, `Frond.triangular`): its segments (pinnae) longest just above its base and shorter to its tip, angled
  up towards it, each a thin rib of its own lined both sides with small rounded lobes (pinnules) leaning to its tip, a gap between each
  (`_pinna`); darker, spreading low from the ground all round (a third as high as wide, as the game's cards stand) and bending a little to
  their tips (`PalmCrown` with no `hub` marker, no trunk under it, each strip as wide as its frond's outline and taking only that share of
  its picture across, so its lobes keep their shape; a short segment's lobes fewer and a little shorter, so they still read as lobes). 288
  triangles at `lod0`, 96 at `lod1`.
- **Broad-leaved plant** (`vegetation/broad_leaf/crown.gltf`): as the game's, a fan of long leaves rising near upright from the ground
  (`Rosette`), each widest near halfway and rounding to a short point, veined as a leaf is: a pale midrib, sunk side veins curving towards
  its tip, a coarser net of smaller veins between them and, in each of its meshes, small polygonal cells (areoles) bounded by the finest
  (`_cells`: a jittered grid's Voronoi cells, two sizes), each a little domed, the veins a little lighter than the blade; lighter patches
  broad and fine, a darker rim, rougher in its veins and patches so its highlight breaks up (`paint_broad_leaf`, 512 wide). 336 triangles
  at `lod0`.
- **Grass tufts on its floors** (`vegetation/grass_tuft/crown.gltf`, a rosette): the three tufts of the forest's picture of them, single
  upright cards about as tall as wide (45 on floor 1), each a clump of narrow blades fanning up from the ground, their tips curling over,
  in the game's dark grass green. 420 triangles at `lod0`.
- **Bushes along its ledges** (`vegetation/forest_bush/crown.gltf`): Matataki's dome of broader leaves in the game's dark blue-green,
  each a cell of the rows along the rooms' edges. 924 triangles at `lod0`.

- **Strands** (each card of the rule its own, `each_card`), each a higher-resolution, higher-poly version of the game's own card, its look
  kept (the owner, 2026-12-08): its garlands strung across its rooms (`vegetation/moss_strand`, `HangingMoss`: a thin stem with tresses of
  Spanish moss hanging from it straight down the world however the strand slopes, gathered in a few clumps, each tress two crossed strips of
  fine kinked branching strands, full at the root and parting into locks that taper to single strands, so it stays open as it shrinks with
  distance; between them short tufts of greener moss growing all round the stem; ten tresses and twelve tufts a card, 320 triangles, where
  15 and 28 cost 0.59 ms of floor 1's 1,800 garland cards, against about 0.3 ms now), the leafy vines along its ledges (`leafy_vine`, `Spray`:
  pointed leaves alternating along a zigzag stem, loosely, angled out and up) and the twisted vines climbing its trunks (`twisted_vine`,
  `TwistedVine`: two thin golden-tan stems twisting loosely round each other, a turn and a half so each ends where the other begins on the
  next card, the twist uneven, their gap opening and closing, the pair wandering a little; two bursts of narrow spiky leaves fanning up and
  down), each card a length of the strand (`tools/vegetation/vegetation/strand.py`) laid along the card from its low v's end to its high
  v's, bent along a curve through the chain's joints (`ChainTangents`, `AlongCurve`: at a joint turning by less than about 70 degrees both
  cards leave it halfway between their ways), so the game's chains of cards are strands curving as vines do rather than bending at each
  joint; and the ivy on its trunks (`ivy`, `IvyCards`), leaves of ivy's shape (a long pointed middle lobe, shorter ones beside it, a
  heart's notch at the stalk; four shapes, from deep-lobed to nearly heart-shaped, with pale palmate veins and a net of fine ones between)
  painted in groups of 16 to 20 on a vine down each cluster's middle, every leaf's stalk on it, either side in turn, tips turned away from
  it (`ivy_clusters`; a leaf whose stalk ended in the air read as fallen, the owner's report of 2026-12-13), each tinted its own way, those
  further back darker, on
  four cards a patch, each a 3 by 3 grid domed a little off the bark and bent round the trunk (`wraps`), darkened as the single leaves were,
  on a wandering stem; 96 triangles. It was 40 single folded leaves a patch at first: 0.94 ms of floor 1, against about 0.5 ms as cards
  (2026-12-12, the owner's: performance first). All a piece's of a kind drawn as one mesh (`Strands`, `pack_model_draw::Extra`): on floor 1
  about 1,800 garland cards, 500 of twisted vine, 160 of ivy and 36 of leafy vine.

- **The canopy overhead** (`vegetation/canopy`, `CanopyPatch`, each card of the rule its own, as a strand's): the game's round cards
  of small bright leaves about the branch tops and across the ceiling (on floor 1 about 420 of them, 20 and 55 of the game's units
  long, upright and tilted every way), each a higher-resolution version of the card: a rounded mass of leaf clusters the card's size, lumpy at its rim as the
  card's picture is (a middle lobe and seven to nine round it, flattened through the card's plane to half their size), 18 large cards
  over the lobes' surfaces facing out to both sides, 36 triangles, each a heap of ten to thirteen of the painted leaf clusters a
  third of its height (`canopy.masses`: the clusters as painted, mirrored at random, those further back darker, laid over each other in
  straight alpha, colour bled under the clear texels and no occlusion there), so a leaf is about as large in the world as on the 260
  small cards it had at first; its ambient occlusion baked as a crown's. In the game's own
  dark green (`GAME_LEAF_MEAN`), so the overhead reads as leaves with body rather than flat sheets. The 260 small cards cost 1.26 ms of
  floor 1 at 1080p on an RTX 3070 (their area stacked deep overhead, and in the sun's shadows); the 18 about 0.55 ms (2026-12-12).

## Matataki's trees

Its trees' leaves (the `ha` frames of its tree pieces) are the tree house's atlas laid out alike (`e02b02`'s fourth). Their canopy band
and their big hanging crown are one crown (`vegetation/matataki_tree`), fitted to the game's cards' box over its trunk: the broad-leaved
crown narrowing up it as the game's cone of cards does (its `cone` 0.45), a ring of six lobes broad at its foot (`foot`, `foot_reach`) and
a lobe in the middle of its foot (`heart`) hiding the flat fins where the game's trunk ends, its limbs grown from the game's trunk in its
round trunks' bark (`MATATAKI_BARK`), in its two regions' own dark greens, (32, 42, 23) (a twentieth brighter in play,
`OWNER_LEAF_SHADE`); 3,000 triangles near. (Laid card by card,
as the forest's canopy, its leaf masses stood out past the crown at the cards' angles, the owner's report of 2026-12-12.) Their fern
fronds are the tree house's fern. Its single trees the game draws on one card (the `ki5x` billboards, seen from Georama; the tree house's
distant trees the same picture) are a whole tree (`vegetation/billboard_tree`): a crown broad and low, its own trunk from the ground into
it (a part of `lod0`, in its bark, so the tree's box fitted to the card's holds it, the trunk the lower 43% as the card's is), standing as
wide as the card both ways (its `round` marker: on one flat card a model with it is fitted to the card's width across both ways, as a
`leaves` model is), in the billboard's own greens, (73, 101, 59) (a twentieth brighter, `OWNER_LEAF_SHADE`), its trunk in Matataki's
round trunks' bark (`MATATAKI_BARK`, matched to their colour, `LIMB_BARK_OF`; the billboard's trunk, (27, 21, 9), is darker for the
crown's shade painted on it). 2,000 triangles near, 702 far (Georama's view).

Its tussock grass (the `kusa`, `kame`, `ho` and `ie` frames' cards of `e02t01`'s third picture, u 0.045 to 0.21 and v 0 to 0.286, on its
roofs, rocks, ledges and round house posts: tufts rooted at the card's foot, their blades rising and arching, as the picture's top row is
the card's foot) is the forest's grass tuft, a copy in the picture's yellow-olive (`crown_matataki.gltf`, (119, 117, 25),
`GAME_LEAF_PLACES`).

Its ivy trailing from its eaves and over its fences (the `tuta` and `kusa` cards of `e02b05`'s first picture, its right half) and the
creeper hanging over its houses, wells and deck edges (`e02t01`'s ninth, u 0.25 to 0.5, v 0.5 to 1) hang as curtains: an `each_card`
rule lays `vegetation/ivy_curtain` along each card (`IvyCurtain`, `ivy_curtain`): a mass of the ivy's painted leaf clusters along its
top, six to eight strands trailing down from it to lengths of their own, their clusters smaller towards their tips, each on a thin stem
(the clusters centred on it and turned little, so their painted vines follow it),
standing a little off what it hangs over; the pictures' dense tops and trailing tendrils, their top rows the cards' feet. The ivy in its
picture's dark green, (39, 56, 23), the creeper a copy in its yellow-olive, (86, 85, 38) (`crown_creeper.gltf`). 274 triangles a card;
about 0.05 ms in Matataki at 1080p on the RTX 3070.

## Matataki's moss mats

The yellow-olive cards the game hangs over Matataki's eaves and down its walls' tops, decks' edges and rails (`e02t01`'s third picture, u 0
to 0.5, v 0.286 to 0.75, lying on roofs' lips and down fascias and walls) are moss, a carpet of it as the owner's reference: a `mat` rule
lays `props/moss_mat`'s moss on each card in its place (`crowns::MatMoss`): each of its triangles on both its faces, each 0.05 off its own
side (the game draws them from either side, many facing into the roof or wall they lie on), the picture down it across the card's own v
from whichever end of it lies higher (moss grows down from an eave or a ridge; the game lays the cards either way up), cut at 0.85 of it,
and across it at the same scale, the world length its v span runs, so the cushions stay round on a long eave. The trunks' carpet of moss
(`MossLayer`) in the picture's yellow-olive, (85, 84, 37).

## The Demon Shaft's lichen

The Demon Shaft paints its walls' and pillars' feet with growth (`d07m01`'s sixteenth picture, its lower half, and its copy `s5101`'s
thirteenth in the scene `s51`): cards up the walls, the picture's dense edge (its highest v) at the floor and fading up about a metre, and
cards lying round their feet, fading out about two, many joined in strips round a pillar's foot or a wall's corner. A `fringe` rule keeps
the game's cards and lays lichen over each (the owner, 2026-12-13: lichen rather than grass) as a mat rule lays its moss (`crowns::MatMoss`
with `from_high_v`: on both its faces, standing 0.04 off, thick at the picture's dense edge whichever way up the card lies, cut at 0.85 of
the way across, its picture across it at the same scale). The lichen (`props/lichen_fringe`, `LichenLayer`, `paint_lichen_layer`, 1,024 a
side) is a cut-out layer of foliose rosettes, each a ring of rounded lobes lying flat with raised rims and veins from its heart, in two
sizes, overlapping where they grow together, with a granular crust between, in patches with the stone showing through, thick at its foot
and breaking up to a ragged edge; (54, 66, 44), the game's picture's grey-green (60, 69, 48) a little darker and greener, so a wall lit
in the shaft's warm light over the game's dark painting is about as dark as the game's (the owner's look, 2026-12-13, took a paler sage
down and about 5% greener). About 0.25 ms more on the first floor's starting room, on the RTX
3070 at 1080p.

A fringe rule's model without a `moss` marker stands tufts instead (`crowns::FringeTufts`): a model about a unit tall, laid as an `each_card`
model is, straight up along each card's dense edge triangle by triangle (a strip's tufts follow its turns), as tall as `kFringeUpright`
(0.7) of the band on a card standing up and `kFringeFlat` (0.35) on one lying down, where a second row 0.7 as large and half as many stands
0.4 of the band out; `kFringeSpacing` (0.6) of their size apart, a short stretch its share by chance, each placed and sized a little apart by
a hash of where it stands. None ships one yet.

## Matataki's signs

Moss grows over Matataki's signs (the owner's item 10), the game's boards and their lettering kept, a carpet of it as the owner's reference
of moss on wood (2026-12-13; moss hangs only where it would hang free, which none of these does): `overgrown` rules over each sign board's
region of its picture (its shop signs on `e02t01`'s pictures 3, 8, 11, 12 and 13, and `e02b01`'s tenth; each region the board's own uvs,
so a board spans it whole) lay `props/sign_moss`'s moss over each board from its top down, drawn with the game's board rather than in its
place. A group of a rule's cards (their boxes overlapping, with no other rule's, so a bush in front of a sign doesn't take it; never cut
into cells) is a sign only if its uvs span nine tenths of its region each way: Matataki's torches use narrow straps of the shop signs'
region. Each of its triangles (`crowns::OvergrownMoss`; not those looking down, as moss grows on wood, not under it) is overgrown down
from the group's top as far as the moss's picture reaches, 0.85
of the model's `moss` marker's height (2.5 units, 25 cm), cut there, a shell standing 0.05 off it the way it faces, its picture along the
face's own level way and down it at that height a side; the board's top laid along the board and out from its middle to its edges, thick
over it. The moss is the trunks' carpet (`MossLayer`) in the green of Matataki's trunks' mossy feet, (47, 61, 26).

## The Treant's grove

The grove where the Treant stands (sub-map `s03` alive, `s23` withered, both of Matataki) lays its plants out as Wise Owl Forest's atlas
does (`s0302`'s and `s2302`'s third pictures, the forest's regions to within a few texels): the forest's rules on them, alive the forest's
plants (its canopy the grove's brighter green, (46, 75, 13), its moss the grove's olive), withered a copy of each plant in the withered
grove's browns (`crown_withered.gltf`: fern, broad-leaved plant, ledge bush, moss, leafy and twisted vines, ivy, canopy and grass tufts,
each to its own region's colour, (43, 37, 26) to (72, 63, 42)). Its grass clumps and ivy strips (`s0301`'s and `s2301`'s fourth
pictures) are grass tufts and ivy, alive and withered alike. A plant whose own colours are the owner's (the moss, the twisted vine) names
its leaf picture in `GAME_LEAF_FILE` for its places' copies. The Treant's own leaves (its hair, `s2304`'s third picture) and the band of
leaves under the canopy's edge stay the game's.

## The forest's bark

Wise Owl Forest's great trees are the game's own map geometry, bark pictures wrapped round them. With High Detail Meshes on, they're drawn
finer in a bark of our own ("The forest's trunks"); the game's pictures are painted anew too, for its parts no rule takes (the atlas's
planks, log ends and fences) and for the trees with High Detail Meshes off (`tools/vegetation/vegetation/forest.py`, the generator's
`FOREST_PICTURES`), each picture at four times the game's
detail, its normal map (green down the picture, as the data's) and occlusion map with it, at the paths of the game's picture and maps
(docs/PC.md, "Game data"). Its layout is the game's, set down as numbers measured from the game's pictures, the painting ours:

- `d02b01` and `d02b02` (d02m01's pictures 5 and 1, the trunks' bark), tiling both ways: plates of bark in long, warped cells up it
  (`_cells`, five times taller than wide), the near-black fissures between them ragged, each plate its own shade, streaked along the grain
  and rough with crust, pale lichen flecking the ridges; a band of fine, stippled yellow-olive moss across rows 0.12 to 0.48 (0.04 to
  0.48), densest at 0.22 (0.25), drips running on down below it (`Moss`). The bark's brightness brought to the game's spread below its
  moss (`FOREST_BARK_SPREAD`, its percentiles), then its mean colour matched to the picture's, (52, 45, 24) and (51, 46, 23).
- `d02b09` (picture 8), the atlas beside them (`ForestAtlas`): two weathered planks across its top-left quarter's upper half, a log's cut
  end and a patch of rough bark below them, bark with a dense strip of moss down columns 0.125 to 0.375 across its lower left, and its
  right half bark with a thinner strip of moss and two long cracks; each part's mean colour matched to the game's there.

Each picture has copies at other paths, in the forest's other areas, its sub-maps (`s44`, `s46`, `s84`, `s97`) and the title's demo
(`rmdat`), found by their bytes; the pack holds each file once, the first of its paths, and its `copies.json` names the others
(`datapacks::AddCopies`). About 12 MB in all.


## The forest's trunks

Its trees' trunks (the game's `d02b01` and `d02b02`, d02m01's pictures 5 and 1) and branches (`d02b09`'s lower left quarter, picture 8),
and their copies in the forest's other areas, its sub-maps, the boss floor and the title's demo, are taken by `bark` rules: each part (a
trunk, a branch: an open tube of the map's, some with roots spreading at its foot) kept in its shape and place, made finer as the rocks
are but never rugged (`crowns::BarkMesh`: each triangle cut into sixteen, its facets rounded), in our own bark on its own uvs. These run
the ways the game's do, each laid at the bark's real size (the model's `bark_tile`, 20 units a side), the units the game's picture spans
on the part measured from its triangles (their median); round a part whose picture closes round it (a seam: one place, two uvs apart by
more than half its span) a whole number of times, so the seam meets. The bark (`props/forest_trunk`, `props/forest_branch`, the
generator's `FOREST_BARK`) is a relief as Norune's and Matataki's, long plates between deep, near-black furrows, its brightness brought to
the game's bark's spread and its colour to the game's below its moss, (52, 44, 26), the branches' (43, 34, 21); its normal map shallower
than its furrows (`normal_depth`), as the forest's lights from above flared on steep furrows' walls in thin bright lines.

Its moss is a cut-out layer over the bark, 0.15 off it, where the game's pictures have theirs (the rule's `moss`): on the trunks a band
thickest about a quarter of the way up the picture (0.25 on `d02b01`, 0.2 on `d02b02`), run out by about half way (0.55, 0.5), and as
thick below it to the foot, which the game's leaves bare; on the branches a strip down one side (u 0.235 of the atlas, run out by 0.41).
The layer is a skirt's picture (`MossLayer`) laid along the band and across it from the thickest line, so its ragged edge is the band's
edge; the game's fine yellow-olive moss, its colour that of the game's texels yellower than nine in ten of its bark's, (66, 67, 21). About
1,250 triangles a trunk; on floor 1 at 1080p on the RTX 3070 the trunks cost about 0.2 ms and their moss 0.4 (alpha-tested, over much of
a trunk's foot), 0.6 ms in all.

## The forest's rocks

Wise Owl Forest's rock piles (the `st` frames, 10 to 16 rocks a pile, each rock about 42 triangles, the left half of the game's `d02b10`,
d02m01's picture 9, and its copies, one rule over that half; the boss floor's set's, its picture 14's lower left quarter, the boss floor's,
the sub-map `s46`'s and the title's demo's) are the game's rocks made finer, each in its place, by a `rock` rule, in our own stone rather
than the game's atlas: each part (a rock) has each triangle cut into sixteen (`crowns::RockMesh`), wound to face the way its normals do
(some of the game's rocks' triangles are wound the other way), each point rounded a little towards its corners' tangent planes (Phong
tessellation, 0.12 of the way: further made balls of the boulders, seen in `s46`) and pushed along the rock's smoothed normal by a rugged
noise of its place (`Rugged`: broad bulges, sharp ridges, fine grain; a fourteenth of the rock's size at most), so neighbouring triangles
agree and the rock stays closed; its normals smoothed over the new surface, but not across an edge where the game's faces meet at more
than 25 degrees, so a boulder keeps its faces; its own uvs, each of the game's triangles projected along the axis it faces most, a
picture's side to 30 units (3 m). Its material is `props/rock/model.gltf`'s, our own stone (`ForestStone`,
`paint_forest_stone`: lumpy, grainy blue-grey rock, pale lichen on its high patches, dark moss stippled over much of it), its brightness
brought to the spread of the game's two rock pictures and its mean colour theirs, (40, 48, 44). About 670 triangles a rock; every pile on
a forest floor drawn costs nothing measurable (RTX 3070, 1080p).

## Props

The same rules lay models that aren't plants where the game draws a card or a board of something solid (`props/<name>/model.gltf`, made by
the generator's `PROPS`, `tools/vegetation/vegetation/props.py`, coloured to the game's picture by `GAME_PROP_MEAN`):

- **Chain** (`props/chain/model.gltf`): the Dark Genie's castle's iron chains (sub-map `s14` and the title's demo), each a straight card of
  the game's from post to post, laid along it (`each_card`): 34 interlocking links, each a quarter turn from the last as the game's picture
  draws them face on and edge on by turns, with a little play; a tube of three sides round eight points (1,632 triangles, over the repeated
  props' 600 so its links are the picture's, the look first; 36 cards in all), dull grey iron, pitted and rusted in patches, darker where
  each link holds the next. The game's chain reads deep blue in the castle's light, the card facing its blue light; the links, round,
  catch it less.

- **Fence logs** (`props/fence_log/model.gltf`): Norune's fences round its houses (each house's `saku` or `dodai` frame), a split-rail
  fence of rough round poles lashed with rope at its posts (the owner's reference, 2026-12-12). A `poles` rule takes the fence's boards
  and posts by the band of the house picture they show; each part (its triangles joined by their corners) is a pole along its longest way
  (its longest edges', face diagonals left out), through the middle of its box across, as thick as it is across (`crowns::PoleOf`); the
  log, radius 1 round y and 0 to 1 up it, its girth wandering and bowing a little, is laid along each, its bark running on along the pole
  for its length (its first primitive's v), its cut ends end grain. Where a rail's end meets a post, the model's `lashing` node (a short
  band of rope round y, its wraps and twist painted and in its normal map) goes round the post there, as tall as the rail is thick, twice.
  84 triangles a log and 32 a lashing: a section of two rails, a post and two lashings about 320, under the owner's 400. Its colour is the
  band's, (94, 72, 51), darkened by the fifth more that round logs read on the screen in the sun than the flat boards, (77, 59, 42).

- **Rail fence** (`props/rail_fence/model.gltf`): Norune's rail fences the game draws flat (the `nuki` cards along the windmill's hill and
  round the mayor's grounds), each card two rails between two posts in its picture. The `each_card` rule's model has `rail` and `post`
  markers (`Made::rails`, `Made::posts`): each card is made poles (`crowns::CardPoles`), the rails along it (its v, which runs along
  Norune's fence cards, their u up them) at 24% and 71% of the way from its low u edge, its foot, and an eighth of its height thick, a
  post across it at each end (one where two cards meet), and laid with the same rough logs and rope lashings as the house fences, in the
  picture's darker wood ((35, 29, 12), darkened as the fence logs are).

- **Rope railings** (`props/rope_rail`, `props/rope_strand`): Matataki's rope handrails (the owner's reference: rope sagging between
  rough posts, a clean version of the game's). Its stairs' handrails the game draws as cards of a hanging rope, one a section (picture
  `e02t01`'s third, its bottom left: Kakao's stairs, the houses' `ka` frames): an `each_card` rule whose model has a `sag` marker makes
  each card a rope (`crowns::CardPoles`), hung from the card's high v end's corners (Matataki's cards run v up them) down through 83% of
  the way to its low v end's middle, as the picture's arch hangs, its lengths a radius longer at both ends so the turns show no notch, in eight straight lengths of rope, a thirtieth of the card's width thick. Its strips of rope (the
  same picture's top left: Baron's terrace, the `kusari` frames, the barrels' and torches' ropes), already hanging in a sag of cards: a
  length of rope along each (a `rail` marker at its middle), six tenths of the strip's width across. A length of rope is a six-sided tube
  of 12 triangles, its twist in the rope picture. The vine-wrapped strip on its right is the stairs' posts as well as ropes, and stays the
  game's.

- **Round trunks** (`props/trunk/model.gltf`): Norune's trees' trunks and their branch stubs (the `miki` frames, the band of its tree
  picture they show, `e01t01`'s seventeenth, u 0 to 0.5 and v 0.355 to 0.485), each a prism of five flat sides, are round, in a bark of
  our own. A `trunk` rule makes each part (its triangles joined by their corners) a tube of twelve sides (`crowns::TrunkOf`,
  `crowns::TrunkTubes`): its axis a pole's (`PoleOf`), rings as far apart as it's thick (three to twelve), each at its corners' middle
  there, as wide as their mean distance from the axis and shaded as the game drew the part there (colours only where the game's part has
  them; Norune's trunks the game lights as it draws, and so is the tube). Its bark is a tiling picture laid at its real size (the model's
  `bark_tile` marker, its size a side of it in units, 7 for Norune): round each tube a whole number of times, as near that as the tube's
  mean girth allows, and up it by the way along it from the height its foot stands at, so a branch's bark carries on about where its
  parent's is (without the marker, a picture of the trunk once goes round it once and up it as far as each ring's place along the game's
  band, the rule's region). The bark (`barkfield.BarkRelief`, `paint_bark_relief`, 1,024 a side) is painted from a relief rather than
  from noise: furrows winding up the trunk where a gradient noise drawn out five times up it crosses its middle (ten round a tile),
  joining and parting as a real bark's do, flat-topped plates between them with finer shallower furrows here and there, breaks across now
  and then, fibres up them and a crust; its colour (the furrows' dark, the plates' light), its normal map and its occlusion (how open each
  texel is to the sky over the relief) all from that one relief, so the furrows darken and the plates catch the light together. Its mean is
  the band's bark between its mossy foot and the crown's shade, (106, 92, 68). The moss is a layer of its own, not painted into the bark,
  so it can be laid over what wants it: the model's second material, cut out (`MossLayer`, `paint_moss_layer`, 1,024 a side, a
  carpet of moss as the owner's reference of 2026-12-13 grows on bark and wood: from one heightfield, cushions packed on a jittered grid in
  two sizes with a granular fuzz of shoots over them, lumpy and thick in its clumps and broken into holes where the bark shows, its edges
  the cushions' own, its crowns lit and the crevices between them deep, thick at its foot and thinning up it in ragged tongues), its mean
  the game's trunks' mossy feet,
  (110, 118, 51). The model's `moss` marker (its x a height in units, its y the material, its size a standoff) skirts the tubes with it
  (`crowns::TrunkMoss`): a shell of each tube from its foot up to that height above its tree's foot (its own foot, or that of a tube either
  end of it stands against, a stub on its trunk or a branch on its parent, so trees at heights of their own in one piece each have theirs),
  cut there, standing that far off the bark, its picture round it as the bark's and up it from the tree's foot to the skirt's top; 9 units
  for Norune, standing 0.08 off. The game's triangles
  are still the tree's trunk, so the crown's limbs grow from the tube's top as from the game's, in the crown's own bark, the trunk's
  relief painted from its seed and matched to its colour (`NORUNE_BARK`, `MATATAKI_BARK`, `LIMB_BARK_OF`), so they leave it as one.
  A part whose bark follows neither way along its axis closely (a
  stub shorter than it's wide, its axis across it) stays as the game drew it, the plant's other parts tubes. About 220 triangles a trunk;
  Norune facing its trees costs about 0.03 ms more on an RTX 3070 at 1080p (measured with fifteen sides). Matataki's trees (`ki`, `cube3`,
  `obj3`, on the tree house's bark strip, e02b02's fourth, u 0 to 0.125, v 0 to 0.5) are their trunk and branches in one part: a part that
  forks (`crowns::ForkHeight`, the height under the lowest of 32 levels where it crosses in more than one ring) is cut across at sixteen
  heights instead (`crowns::TrunkBranches`), each ring where a cut crosses it (its middle, its mean distance from it, as far along the
  bark there), each linked to the nearest ring of the cut below, a run of rings one tube and each branch's starting from the ring it parts
  from; the trunk (the tube from its foot) stood upright under its top ring, where it usually parts (the game's trunks lean, their flared
  feet pulled one way, which shows plainly on a round trunk), its lowest third or so curving back over the game's foot at the game's girth
  (a foot widened to cover the game's from under the top stood out through the plants about it) and carried a little under the part's
  lowest corner (the lowest cut lies over it); the trunk and its branches up into
  the crown, in their own bark (`props/trunk_matataki`, `BarkRelief` darker than Norune's and lower in contrast, its mean the strip's
  between its mossy foot and its crown's shade, (45, 38, 23)), laid larger (`bark_tile` 14: the trunks are some three times as thick), and
  skirted in a greener moss (47, 61, 26) to 20 units, standing 0.15 off.
  The palms' trunks are tubes in a photographed palm's bark, no moss (`props/palm_trunk_coconut` and `props/palm_trunk_date`):
  Queens' coconut palms (the strip on the right of `e03b01`'s eighth picture, u 0.75 to 1, and its copies in `s33` and `s09`) and Muska
  Lacka's date palms (`e04b01`'s fourth, its right half, and `s17`'s copy). The bark is Poly Haven's Palm Tree Bark (CC0, the owner's
  choice of 2026-12-13; `tools/vegetation/sources/palm_tree_bark`, its colour, normal and occlusion-roughness maps at 1,024 by 2,048),
  sun-bleached and ringed where the old leaves were, laid at its real size: 13 units round (`bark_tile`) and 26 up (`bark_tile_up`, a
  picture twice as tall as it's wide). Its colour is matched to each town's: the strips' between the crown's green at their tops and the
  shade at their feet, (180, 165, 130) and (194, 176, 129).

## The document

`gameplay/visuals/vegetation.json`, kind `vegetation` (schema `tools/datapacks/schema/vegetation.schema.json`), the pack's naming Norune's
three tree crowns on its atlas and its small bush, the shrubs (and Queens', Muska Lacka's, Matataki's and Wise Owl Forest's plants after
them, the same way):

```json
{
  "schema_version": 2,
  "kind": "vegetation",
  "crowns": [
    {"picture": "textures/gedit/e01/e01t01_img-441f9a83d7f9042a_16", "region": [0.5, 0.0, 1.0, 0.5], "model": "vegetation/broadleaf/crown.gltf"},
    {"picture": "textures/gedit/e01/e01t01_img-441f9a83d7f9042a_16", "region": [0.0, 0.0, 0.25, 0.25], "model": "vegetation/broadleaf/crown.gltf"},
    {"picture": "textures/gedit/e01/e01t01_img-441f9a83d7f9042a_16", "region": [0.25, 0.0, 0.5, 0.25], "model": "vegetation/broadleaf/crown.gltf"},
    {"picture": "textures/gedit/e01/e01t01_img-441f9a83d7f9042a_16", "region": [0.375, 0.5, 0.625, 0.75], "model": "vegetation/shrub/crown.gltf"}
  ]
}
```

- `picture`: as packs name pictures (its first level's path without its extension, as `export-png` writes it).
- `region`: u0, v0, u1, v1 of the picture, v down it; two crowns' regions of one picture don't overlap.
- `only_joining` (false if left out): its cards taken only where they join another rule's in one plant; a plant only of them stays the
  game's. Muska Lacka's curling frond, which its palms' crowns and its ground ferns both show, is so.
- `by_corners` (false if left out): its plants are its cards joined by their corners (a palm's crown, its fronds meeting at its hub),
  not those whose boxes overlap, so palms whose fronds reach into each other stay apart; an `only_joining` rule's card over such plants
  joins the one whose middle is nearest ("Palms and rosettes"). Not with `only_joining`, `each_card`, `poles`, `trunk`, `rock`, `bark`,
  `overgrown` or `mat`.
- `each_card` (false if left out): each of its cards a plant of its own, the model (its own unit up y from 0 to 1 from its origin, x across
  the card against the way u grows, z = x cross y out of the face the card's picture reads from) laid along the card from its low v's end to
  its high v's, scaled alike by the card's length and bent along the curve through its chain's joints: a strand (a vine, a moss garland), a
  chain of cards end to end one strand, or a patch lying on a surface. A piece's cards of the rule drawn as one mesh, not grouped into
  plants nor fitted to a box; no level of detail, no limbs; its leaves sway with a `strand_sway` marker ("Swaying").
- `poles` (false if left out): each of its parts (its triangles joined by their corners) a pole, the model (a log of radius 1 round its y,
  0 to 1 up it) laid along the part's longest way as thick as it is across ("Fence logs"). Not with `each_card`.
- `trunk` (false if left out): each of its parts a round tube standing in for it (a part that forks, its trunk's and each branch's), as
  thick as it is at each height and shaded as the game's, in its model's first material up it from the part's place along the game's band
  (the region), still its tree's trunk for a crown's limbs ("Round trunks"). Not with `each_card`, `poles` or `rock`.
- `rock` (false if left out): each of its parts a finer rock standing in for it, its shape, place and pile kept, in its model's first
  material on its own uvs ("The forest's rocks"). Not with `each_card`, `poles` or `trunk`.
- `bark` (false if left out): each of its parts (the map's own trunks and branches) kept in its shape and place, made finer and rounded,
  in its model's first material on its own uvs at its `bark_tile`'s real size, the ways the game's run, round a part a whole number of
  times where the game's picture closes round it; moss over it where `moss` says, in the material its `moss` marker names (its y),
  standing off the bark by the marker's size ("The forest's trunks"). Not with `each_card`, `poles`, `trunk` or `rock`.
- `overgrown` (false if left out): each group of its cards (boxes overlapping, only with its own rule's) whose uvs span 0.9 of its region
  each way kept as the game draws it and overgrown with its model's moss from its top down, as far as its `moss` marker's x (units), in
  the material its y names, standing off by its size ("Matataki's signs"). Not with `each_card`, `poles`, `trunk`, `rock` or `bark`.
- `fringe` (false if left out): each of its parts (a card of growth at a wall's or a pillar's foot) kept as the game draws it and grown
  from its dense edge (its highest v): a model with a `moss` marker its layer laid over it from there as a mat rule's is; else the model
  (a tuft about a unit tall, laid as an `each_card` model is) standing up along that edge and, on a part lying flat, in a sparser row
  further out ("The Demon Shaft's lichen"). Not with `each_card`, `poles`, `trunk`, `rock`, `bark`, `overgrown` or `mat`.
- `mat` (false if left out): each of its parts (a card of moss over an eave, a wall's top) drawn as its model's moss in its place, on both
  its faces, down its own v from its higher end, in the material its `moss` marker names, standing off by its size ("Matataki's moss
  mats"). Not with
  `each_card`, `poles`, `trunk`, `rock`, `bark` or `overgrown`.
- `moss` (a `bark` rule's, none if left out): where the game's picture has moss, `{"way": "u" or "v", "thick": t, "edge": e}`: thickest
  where the picture's uv that way is t, running out towards e either side of it (a skirt's picture laid across it from t to e).
- `model`: a glTF from the data's root, a pack's own, +y up: the node `lod0` (its leaves) at least; `lod1` if it has one; `lod0_limbs` and
  `lod1_limbs`, the limbs drawn where the tree's trunk isn't found; `lobe` markers for limbs grown from it, and the limbs' material that of
  `lod0_limbs`; a `hub` marker for a crown set on its trunk's top, and with it a `spread` marker (its size a factor) for a crown fitted
  that many times as large as the game's cards' box about its middle (a crown on a hub only: one standing on the ground would sink by as
  much); a `trunk` rule's `bark_tile` marker for its bark tiled at its real size (a `bark_tile_up` marker for a picture taller than it's
  wide, its size the units up the trunk) and its `moss` marker for a skirt of moss over its trunks' feet ("Round trunks"), a `bark` rule's
  for its moss's material and standoff (its x, the skirt's height, unused there but above 0 for the marker to count); a `leaves`
  marker for leaves that are strips radiating from its y axis
  (u across, v from tip to base), each swaying of itself ("Swaying"); a `hangs` marker for an `each_card` model whose +x is laid straight
  down the world (the piece's -y) rather than across the card, so what hangs from a strand hangs as it would (turning to the card's own
  across only as the card nears upright); a `strand_sway` marker for an `each_card` model's leaves swaying, each of itself, by its x (a
  share of its card's length), its picture of its size's cells each way; a `thin` marker for a strand thin as it is (a vine, moss, ivy),
  kept out of ambient occlusion's depth, which took a vine for a wall and darkened the rock behind it (`render::foliage::Thin`,
  `MeshDraw::thin`); a `wraps` marker for an `each_card` model laid on a trunk (the forest's ivy, 1.4): its x bent round a cylinder
  behind the card, touching it down its middle, of its size times half the card's width, so its sides follow the bark round rather than
  standing off it as the game's flat card does. Where the game's few-sided trunk bulges past that cylinder the leaves would dip into the
  bark, so a wrapping strand is drawn 15 cm nearer the eye along each vertex's line of sight (`render::foliage::Lift`, Noktus's
  `MeshDraw::lift`: its depth only, where it lands on the screen kept, in the scene's own view), in front of the bark but behind the
  plants at the trunk's foot; the trunks are in other models than the ivy, out of reach as it's built. A plant standing in for one of the game's billboards (a card turned to face the eye) stands as its frame does, never
  turning with the camera (`render::StandInMatrixScope`).
- **The game's greens:** the generator scales each Wise Owl Forest plant's leaf picture, in linear light, so its opaque texels' mean is
  that of the game's card it stands in for (`generate.py`'s `GAME_LEAF_MEAN`, measured from the disc's pictures and kept as numbers;
  `--match-colours` alone on pictures already written), keeping its painted variation: the fern, broad-leaved plant, grass tufts, ledge
  bushes, ivy, leafy vines and canopy. The vines' and the moss's colours are the owner's own choice, kept as the base the shade below is
  laid on; the colours of ours that the owner's shade is laid on are kept as numbers too (`OWN_LEAF_MEAN`: Norune's crowns, `broadleaf`,
  and the hanging moss, `moss_strand`, as first painted). The owner's shade (`OWNER_LEAF_SHADE`, the target's sRGB times it;
  `generate.leaf_target`, which `qa.py` checks against), 2026-12-12: Norune's and Matataki's trees' leaves (`broadleaf`, `matataki_tree`,
  `billboard_tree`) a twentieth brighter, Wise Owl Forest's hanging moss a tenth darker, nearer the original's.
- **Places that paint a plant otherwise:** where another map's picture of the same plant is in other colours, the plant has a copy for it,
  `crown_<place>.gltf`, sharing its mesh and its normal and ORM pictures on disk (in memory each model makes its own), its leaf picture
  scaled to that place's card instead (`GAME_LEAF_PLACES`; `qa.py` checks each copy is the plant's but for that picture). The tree
  house's (sub-maps `s01` and `s47`, and the title's demo): its canopy greyer than the forest's, its ferns a brighter, yellower green.
  Its other pictures are no plants to stand in for: bark, the trees' round shadows on the ground, far trees and the forest's wall drawn
  as single cards.

Read at start-up from the highest-priority pack holding one; the game ships none, so without the pack its crowns are the game's. A pack may
make its own crowns, or other trees' rules, as one document replacing the pack's.

## Turning it on

On by default. A player whose pack list predates it has it turned on once (docs/ITEM_FRAMEWORK.md, "Datapacks"), and a list naming
`generated_vegetation` reads as naming `high_detail_meshes`. Turned off and on in the launcher's Mods page, or in
`datapacks/datapacks.json` beside the data (port/datapacks/README.md).
