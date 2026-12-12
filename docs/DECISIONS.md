# Decisions

Everything here was decided by the project owner. Agents do not change this file on their own: propose a change, and
record it only once the owner agrees. Add new decisions at the end of a section with the date.

## Name

"MoonSea" is private only: Moon Sea is a Dark Cloud location. Leading candidate: **Noktus Nimbus** (short form Noktus).
An invented spelling; *nimbus* is Latin for both a dark rain cloud and a halo of light. Quick web searches found nothing
under that name, which is not a trademark clearance. Before going public: check USPTO, Steam and GitHub. Runner-up: Cloudbreak.

## Scope and stages

Replace all PS2-style rendering with a modern renderer on desktop (Windows, Linux, macOS; x86_64 and ARM64), from assets
converted to modern formats. Phones and Switch are not targets: nothing to test them on. Don't make them hard for
someone to add later, but don't cater to them.

- **Stage 1: a modern renderer with no PS2 rendering systems,** looking the same as retail as closely as it can, with
  real lighting and shadows in place of faked ones, and improved water.
- **Stage 2: enhancements.** Material maps, wind, light probes and bounce light, baked ambient occlusion, and more. Ambient occlusion moved into Stage 1, light probes and
  bounce light into Stage 2 (the owner, 2026-11-15: "Ambient Occlusion is now then. Once that's done begin the audio engine").
- **Later stages:** to be decided from testing and refining stages 1 and 2.
- **Audio moves into Noktus** (the owner, 2026-11-14): the whole audio engine, from the output device to the game's sounds and music, written
  fresh here as the renderer was, reading Kazarov's and PCSX2's for understanding, never copying (see "Open questions" on why nothing is copied).
  Chronicle keeps only the bridge from the game's sound calls. It begins once step 7 is done: [AUDIO_PLAN.md](AUDIO_PLAN.md).
- **Lighting before audio** (the owner, 2026-11-16: "move the audio engine to after step 11 but before presets; that way we can get the lighting
  finished"). The audio engine's slices from 2 on wait until step 11 is done, and come before step 12.
- **The audio swap-over** (the owner, 2026-11-21, each as recommended but one; AUDIO_PLAN.md slice 7): Noktus's output eases its peaks through a
  limiter rather than clipping as the PS2 did (38 of the game's 62 pieces at full volume peak past full scale); voices keep the SPU2's Gaussian
  interpolation by default, with today's brighter cubic as an option (the owner's choice: both); the reverb is the SPU2's, as built from its
  documentation (about 11 dB stronger than Kazarov's approximation), to be checked by ear against the PS2 later; Kazarov's audio stays behind a
  switch (`DC_AUDIO_ENGINE=kazarov`) to compare until the owner says, the audio settings and the Options screen carrying over unchanged.
- **Ambient occlusion is GTAO** (the owner, 2026-11-15: "I am not a fan of screenspace ambient occlusion; I prefer ... Ground Truth Ambient
  Occlusion"). Still worked out from the screen's depth, as GTAO is, but the light between each slice's horizons is integrated as the ground truth
  has it: [STEP9_PLAN.md](STEP9_PLAN.md).
- **Step 11's effects** (the owner, 2026-11-18, each as recommended in [STEP11_PLAN.md](STEP11_PLAN.md)): fire is drawn by Noktus now, brought
  forward from Stage 2 alone (flame, glow, light and heat from Chronicle's place, kind and size; smoke and other particles stay for Stage 2); the
  game's effects add as light, and stacked ones may pass white and bloom (measured: the bridge already lets stacks pass white and bloom, keeping each layer the game's; drawn as light they lost colour, so they stay on the bridge, the owner confirming on 2026-11-19: effects keep the game's look for Stage 1, made modern as Noktus's own in Stage 2, STEP11 slice 5); fog was to be mixed in linear light, remapped to keep the game's mid-distance, but seen in Matataki it washed the dark distance grey under a bright fog, so the game's mix stays by default and fog in light is a switch (the owner, 2026-11-18, STEP11 slice 6);
  characters are blurred by their distance like the world, the character the camera follows always sharp.
- **Mips for the game's textures, cutouts keep their coverage** (2026-12-07; the owner deferred to it after cutouts as geometry was shelved,
  roadmap CUTOUT_GEOMETRY): every colour texture without a chain gets one, alpha-weighted, kept up as the game animates them; cutouts'
  alpha raised by a quarter a level read; 2D and black-keyed textures stay at their first level.
- **Cutouts don't occlude** (the owner, 2026-12-07, after side-by-sides): every alpha-tested mesh (grass, leaves, ivy, and fences, grates and
  railings too) is left out of ambient occlusion's depth, which took grass and leaf sheets for walls and blackened the ground where they dip
  into it (Wise Owl Forest's ledges). In the scenes compared only plants change,
  by a few shades at most: Norune's far bushes and Matataki's leaves beside a trunk (under 0.05% of the picture), a Norune interior not at all.
  Generated crowns are the exception (the owner, 2026-12-08, asking for occlusion between a tree's leaves): a crown is a volume, not a sheet,
  so it takes part (`MeshDraw::volume`), and it stands above the ground rather than dipping into it.
- **Occlusion darkens every light that casts no real shadow** (the owner, 2026-11-17, choosing it after seeing it barely show in interiors): the
  ambient, fires and lamps, and the main light where the world's own surfaces don't cast in it (interiors and dungeons, whose maps cast
  nothing). Only the sun's light where the world casts its real shadows is left to them.
- **Chronicle is ours to expand** (the owner, 2026-11-15: "the project is over and we are the successor"). Where the game's own code stands in the
  way of what Noktus does, Chronicle's port code changes: first, the callers that merge sound sources (the towns' four loops, the dungeons' nearest
  source, monsters sharing one sound) are changed so each source is placed where it is in surround. Nothing is copied from Chronicle into Noktus
  still (see "Open questions").
- **Reverb is the PS2's own** (the owner, 2026-11-15, convinced that Kazarov's approximation isn't better: it sums to mono, is a generic reverb
  shaped per mode, and isn't cleared when the game sets it). The SPU2's reverb is rebuilt in Noktus: [AUDIO_PLAN.md](AUDIO_PLAN.md), slice 5.
- **Sound banks keep their format** (the owner, 2026-11-15): a WAV file per sample with the bank's JSON, read from `data.zip`, not a file per bank.
- **A random floor depends only on its seed** (the owner, 2026-11-30, on issue #5: "The random floor fix we can test and merge"). Where the
  game's floor builder looked past the edge of its grid, it reads an empty cell (or, for Moon Sea's decorative models, a taken one), rather
  than whatever lay there in memory, and it never places a stair outside the grid nor takes more stair candidates than its list holds, so the
  same seed always builds the same floor. A deliberate change to the game's logic; the builder is otherwise the game's.
- **Models are drawn as standard glTF, skinned on the GPU** (the owner, 2026-11-30, each as recommended in the git-ignored
  `roadmap/MODERN_MODELS.md`): the game keeps posing its frames on the CPU, as retail does, and hands Noktus a bone palette per draw
  worked out with its own skinning math; the retail records stay for the game's logic; a pack's glTF replaces what's drawn. Normals are
  skinned on the GPU (lighting follows moving limbs, a small look change); the stencil shadow volumes are retired; players set up once
  more for data version 2; it's in 1.0 (phases 1 to 5, replacing texture packs' slice 3), its clean-up after.
- **Models drawn from glTF take its unit normals** (the owner, 2026-12-01): the disc's normals aren't quite unit length, so lighting
  interpolated across a triangle shifts by at most 5 of 255 in a few hundred pixels of the harness scenes; with the disc's normals the
  repeating scenes were identical. Standard glTF, pack models and the native route need unit normals, so the drawing takes them.

- **Every aspect of the models is modernised** (the owner, 2026-12-01), not only their storage and drawing: before 1.0, besides phases 1 to
  5, the glTF's materials drive the drawing of every model (the game's states only overriding what it changes in play), shape keys are
  posed on the GPU, cloth moves to a modern path (Original and Enhanced kept), and the game reads no PS2 model format in play (route C).
  All within stage 1's same look; look upgrades stay stage 2's, each with the owner's yes.

- **Surface detail: normal maps worked out from the game's own textures** (the owner, 2026-12-01, after a side-by-side on Norune against
  AmbientCG's CC0 surfaces by kind): each texture's brightness, its broad painted shading taken away, read as height. The world only for
  now (towns, dungeons, interiors, Georama parts; not characters or monsters, whose painted faces and clothes read wrongly as shape); on by
  default with an Options row to turn it off; baked ahead by the converter beside each texture, so that a pack can replace any map, at the
  game's size or with more detail, as it replaces textures: the owner expects the community to bring upscale packs with their own normals.
  The maps reach players with route C's layout raise (M4), one setup for both, rather than a raise of their own.
- **Highlights from material maps** (the owner, 2026-12-08: "add normals and material maps for our new plants, grass, and leafs ... it will go a
  long way to adding back the missing highlights"): surfaces with a roughness of their own catch each light's highlight (GGX, glTF's
  non-metal): the generated plants and any pack model whose roughness is packed with its occlusion, and the grass blades, a soft sheen. The
  game's own surfaces stay without, as Stage 1 keeps their look.
- **Models from datapacks** (the owner, 2026-12-02, each as recommended): a pack's model lies at the very path export-model writes it,
  `.glb` or `.gltf`; a joint that isn't one of the model's frames makes the model fall back in 1.0 (new bones later); a picture keeping
  export-model's game texture name binds the game's texture, so faces keep blinking and texture packs apply; shadow models stay the game's
  until real shadows retire them; a mesh on a node with no frame mesh of its own draws with the model's first mesh frame, skinned.
  Per-vertex occlusion from the world's shape was tried and dropped the same day: soft on the game's coarse meshes.

## Rendering and look

- **Stage 1's bar:** it must look visually the same as Chronicle and PS2, so that it looks correct.
- **Anything that cannot be made to look correct** gets raised and discussed one issue at a time, then we work out how
  to overcome it. No quietly accepting a difference.
- **The retail look can stay** as long as it doesn't get in the way of the above. No PS2 rendering wherever that can be
  helped: the retail look is a result the modern renderer produces, not a second, PS2-style render path.

- **Artist intent decides lighting.** If lighting changes can't be avoided, keep what the artist meant. Where that isn't
  clear, it goes to the user for a decision, under "Issues to discuss".
- **Water is in Stage 1,** as an improvement.
- **HDR from the start, SDR by default.** High quality, so that nobody needs Special K or RenoDX.
- **Every setting is tunable,** with Low, Medium, High and Ultra presets. Ultra is the engine's limit.
- **Low is the floor, and Chronicle is its visual benchmark.** Low must look the same as or better than Chronicle with Kazarov, and
  ideally run better. It may turn features off to get there. Medium, High and Ultra are each improvements on it. Stage 1's
  comparison uses Low. Decided 2026-11-03.
- **The presets' shape** (the owner, 2026-11-21, [STEP12_PLAN.md](STEP12_PLAN.md)): every quality setting a row of its own on a Video >
  Quality page beside the preset row; Low keeps small real shadows; the first start picks a preset from a table of GPUs and steps down once if
  the first load runs slow; two frames in flight built behind a switch for the owner to compare.
- **Steady frames with no hitches are a requirement at every preset.** Poor frame times get ironed out in an optimisation pass later
- **Modern, low-latency, smoothly paced, and 1080p on a laptop GPU.** The pipeline is built to modern practice for latency and pacing. The goal: without the improved rendering, the game runs smoothly at 1080p on the owner's laptop GPU (an NVIDIA T1200), as the owner believes PCSX2 manages there. Code quality and features aren't given up for it, and it can be improved on later. Decided 2026-11-07.
  in the project's life. Low's performance goal is this, not a lower average than today, which at 0.3 ms of GPU time isn't a
  meaningful target. Decided 2026-11-03.
- **The fog fix is accepted.** Chronicle plus the fix is the new reference. Decided 2026-11-03.
- **Reuse Kazarov's Vulkan plumbing, with credit** (`CREDITS.md`). Everything PS2-shaped is written fresh. Decided 2026-11-03.
- **Optimised Vulkan only,** with MoltenVK on Mac. Decided 2026-11-03.
- **Our own render graph,** kept small. Decided 2026-11-03.
- **Frame pacing goes wherever the code fits best.** Decided 2026-11-03.
- **Modern frame pacing.** Frames are paced to the display, however current practice does it best. Decided 2026-11-03.
- **Variable frame rates and variable refresh displays are supported, if possible.** A frame's motion is sampled for when it will really be shown, so nothing assumes a fixed interval. Decided 2026-11-04.
- **The old renderer stops running before steps 6 to 12.** The owner's order: nothing of Kazarov's renderer runs by default. See [REMOVAL_PLAN.md](REMOVAL_PLAN.md). Decided 2026-11-06.
- **The old renderer stays available for testing, until step 13.** `DC_RENDERER=kazarov` turned it on, so a bug could be placed in one renderer or the other and Noktus compared with it live. Noktus stayed the default. Decided 2026-11-07; the toggle and the old renderer left the build at step 13, on the owner's go-ahead, 2026-11-25.
- **The scene stays in gamma through step 5 and goes linear with real lighting in step 7.** Every blend in the game was made for gamma colour, and nothing can be tuned for linear until the passes and lights it sits on exist. So step 5 builds float targets, output and HDR around today's values, the switch comes with the first thing that needs it, and a first pass over the blends follows at once, so the game doesn't stay wrong until step 11. Side-by-side pictures of linear are still made in step 5, so surprises come early. Decided 2026-11-06.
- **The interface and HUD get their own layer in step 6, and never touch the scene's depth.** It needs real passes, since the game draws 3D, grabs and other 2D after interface draws today. Depth stays a clean picture of the 3D world, because tools such as ReShade read it for their effects and a layer in it would spoil them. Decided 2026-11-06.
- **What's drawn is clamped as an 8-bit target would until the scene goes linear in step 7.** A stopgap against "no clamp before the output transform", without which the game stops looking like today's. Decided 2026-11-06.
- **Motion vectors are built with the real passes, and anti-aliasing follows as soon as they're ready.** The owner calls anti-aliasing badly needed, once the renderer can take it. Each pass writes its motion as it draws, in step 6, from the previous and current places Noktus already tracks. The interface goes on after anti-aliasing, so the game's 2D stays sharp. Decided 2026-11-06.
- **TAA first, and only TAA for now.** Our own, on the motion vectors from step 6. FSR is planned at the least, and likely DLSS and DLAA as well, so the motion vectors, depth and jitter are built to the conventions those take, and they can be added later as settings. Decided 2026-11-07.
- **Chronicle says what and where; Noktus decides how it's drawn.** Chronicle tells Noktus what the game has and where, from the vanilla assets and
  logic: a fire here, this size, this strong. Noktus decides what to draw there, with modern rendering. Vanilla screen tricks (framebuffer copies laid
  back, scanline wobbles) are replaced by Noktus's own effects fed by that description, not drawn through Noktus as they were. The owner, 2026-11-15.
- **Fires' heat shimmer is replaced by a modern one.** The vanilla shimmer (`CFireOmni::DrawRaster`: a copy of the screen above the flame laid back
  with each scanline shifted, at half vertical resolution, with no depth) gives way to Noktus's own heat distortion, fed by each fire's place and size.
  The owner, 2026-11-15: see [HEAT.md](HEAT.md). Built as a bridge (the owner's choice): the game's flames stay as they are until modern fire.
- **Water looks and behaves like real water,** in a PBR way and without much cost, with a slight shift to a fantasy blue where the game's water is too
  dull and grey. The owner, 2026-11-15 ("The water should look and behave more like real water without too much performance impact in a PBR like way.
  with a slight shift to a "fantasy blue" if the water is too dull and grey"): water's look changes by default in Stage 1. See
  [STEP10_PLAN.md](STEP10_PLAN.md).
- **Water's reflections are planar at High.** The scene drawn again from a camera mirrored in the water's plane: screen-space reflections on water
  are bad when the camera turns. Below High, screen-space reflections, with generic cube maps where they miss. Ray-traced reflections are kept in mind
  for when FSR and DLSS are added, but not wired up. The owner, 2026-11-15 ("Lets do planar reflections; I strongly dislike screenspace reflections
  over water when rotating the camera ... The low setting we should use generic cubemaps for the fallback of missed screenspace reflections when
  reflections are not on high. We should also consider implemented ray tracing when we implement FSR and DLSS ... but to not outwardly wire it up").
  See [STEP10_PLAN.md](STEP10_PLAN.md).
  The generic cube maps are generated from the frame's sky; ideally, cube maps made from each area itself (the owner, 2026-11-15: "I approve of using
  generated cube maps of the sky", "Ideally we would use a cubemap made from the projection of each area").
- **Render resolution, with menus at full resolution.** Fullscreen is always the screen's own size. A render scale (25% to 100%, with 720p, 1080p,
  1440p and 2160p steps) sets the world's size, and the interface and menus are drawn at the window's own size, as modern games do. FSR or DLSS
  later replace the upscale in its place. The owner, 2026-11-15: see [RENDER_SCALE.md](RENDER_SCALE.md).
- **Anti-aliasing at the picture's own size: TAA with a light sharpen, and SMAA.** TAA is always native; upscaling is left to FSR, and possibly DLSS. The aim is the most anti-aliasing for the least blur. SMAA, of one frame, is the cheaper choice beside it. One setting in the Options screen's Display tab, Off by default: Off, SMAA, TAA. Decided 2026-11-09. **SMAA is the default** (the owner, 2026-11-16, in place of Off: the cheaper of the two, about 0.25 ms under TAA at 1440p on the RTX 3070). **SMAA T2x is dropped** the same day: "less code to manage, and it looks like crap compared to SMAA and TAA".
- **Step 7's linear scene: Khronos PBR Neutral, clustered point lights, the interface and fog kept as today.** The tone map is Khronos PBR Neutral, which leaves colours up to about 0.8 as they are and eases only brighter light. Point lights (fires, lamps) are drawn by clustered forward lighting. The interface stays in display encoding, laid over after the tone map, so retail 2D stays exact. Fog keeps today's look, mixed in display encoding, until step 11 revisits it with haze. Decided 2026-11-11. See [STEP7_PLAN.md](STEP7_PLAN.md).
- **Light falls on what's solid; what the game blends keeps its own encoding, as a bridge.** The game's effects, see-through surfaces, blended layers and its own depth of field and haze are stacks of layers made to add up in the display's encoding, and lose their look in linear light. While they draw, the screen holds that encoding, converted exactly in and out; the solid world is linear, where per-pixel light, real lights and shadows go. The owner's direction (2026-11-11): diverge from the original where it improves on the artists' intent, shown in rendered light, rather than keep the original look at any cost. So this is a bridge, removed piece by piece as each is replaced by its modern kind: torches and fires by particles with real lights, glows by emissive surfaces with bloom, the game's depth of field and heat haze by modern passes of their own (the haze and depth of field are to be replaced, not repaired). See [STEP7_PLAN.md](STEP7_PLAN.md).
- **Light as modern games light, its brightness correct, tuned for art where wanted** (2026-11-13, the owner's direction: "We should rewrite the game's lighting rendering to do what modern games do for lighting. I understand that will change the look some and that's okay. This is part of the improvement process. We should make the lights have a correct amount of brightness. If we need to change it for artistic value we can."). The game's light, summed in the display's encoding and multiplied into its art there, gives way to light in linear light: the art's colour decoded, each light an intensity in linear light, falling off with the angle it strikes at and adding up as light does, through exposure and the tone map. Each of the game's lights is converted to its intensity once, calibrated so that a surface facing it squarely is as bright as the game made it; from there the rules are physical, and any light can be tuned by eye. This answers slice 3's question of how far light past the art goes: in light. See [STEP7_PLAN.md](STEP7_PLAN.md), slice 4.
- **The linear scene is the default** (2026-11-12, the owner's choice). Chronicle turns `VulkanHost::linear` on; `DC_NOKTUS_LINEAR=0` turns it off, to compare. Bloom and emissive surfaces are built on it, the modern effects that follow in [STEP7_PLAN.md](STEP7_PLAN.md) 2a.
- **Alpha-tested holes are cutouts, and draws writing no depth are decals.** Holes whose edges filtering softens (fences, palms) are drawn with the opaque surfaces, as modern renderers do, accepting that edge pixels can differ where the order changes; TAA smooths them. Draws that write no depth are a decal class, drawn after the opaque surfaces in the game's own order. Decided 2026-11-07. The opaque surfaces go nearest first, and the cutouts after them in the game's order, so a soft edge always blends with the solid world behind it (the owner, 2026-11-08).
- **What blends goes back to front, except the world's own layers.** The owner's direction (2026-11-08): where changes are made, they move toward modern, PBR-minded pipelines rather than the PS2's. After the solid world come decals and the world's own layers (ground, sky and water laid one over another, and the title's, opening's and attract's pictures) in the game's order, much as decals, since the game means that order; then whatever blends among characters, moving parts, effects and fishing, transparent surfaces and effects together, back to front. Sorting the world's layers too restacked the title's clouds and lost the Forest floor's painted detail. Accepted by the owner on 2026-11-08, with its pictures as the reference.
- **Rendering and game logic run on separate threads: at least 2, scaling to as many as 8 where the work allows.** Game logic itself stays one thread, since it's retail code that doesn't change; the rest of the threads go to rendering and loading. Decided 2026-11-04.
- **Desktop only.** Windows, Linux, macOS. Phones and Switch are dropped as targets, left possible for someone else.
- **macOS is left untested** (the owner, 2026-11-16: "We don't care about MacOS since i cannot test it"). Nothing is done to break it, but no
  step waits on it, and step 4 is done with Windows and Linux.
- **Render passes replace the game's draw order.** A render graph: named passes with declared inputs and outputs, fed by
  a scene the game submits, rather than draws issued in sequence.
- **PBR standards win.** Get as close to Chronicle as possible without breaking them. That means linear HDR lighting,
  per-pixel light and shadow maps for the 3D scene. Where a retail look can only be had by breaking PBR, PBR stays and
  the look gets matched by tuning (lights, materials, tone map).
- **Tints become real shadows and lighting in Stage 1, where possible.** Where retail fakes light or shade with a tint,
  Stage 1 uses the real thing. Effects that only happen to be tints stay as a colour value, such as the monster
  element flash, colour cycle and fade: nothing about them is lighting.

- **Licence: MIT,** matching Kazarov. Noktus holds only new code, plus Kazarov code under its MIT terms, and nothing
  copied from Chronicle, which has no licence. Decided 2026-11-03.
- **Minimum hardware: RTX 20 series and its AMD equivalent, at the lowest settings.** GTX 10 series is welcome if it works, but nothing gets rewritten for it. Nothing above Low has to run on the minimum. Decided 2026-11-04.
- **Credit, and never sold.** Noktus comes from the Chronicle project and says so, crediting its contributors (`CREDITS.md`). Adubbz gave the owner permission to base this work on theirs,
  reported by the owner 2026-11-04, and carrdylan52 the same, reported 2026-11-23: it can't be sold. The project will never go commercial. Decided 2026-11-04.
- **Code layout.** Renderer code lives in this repo and plugs into Chronicle as a library, as Kazarov does.
  Chronicle-side work is on Chronicle's `noktus` branch. Decided 2026-11-03; superseded by "One repository" (2026-11-29).
- **One repository.** Chronicle's `noktus` branch is merged into this repository with its history, flattened into the root (`port/`,
  `tools/`, `scripts/`, `cmake/` beside `src/`, `convert/`, `launcher/`), and one top-level CMake builds the game with the renderer, the
  converter and the launcher. The PS2 matching decompilation (`ps2/`) and its build stay in the Chronicle repository, which gets a last
  commit pointing here and is archived. Every Chronicle author's permission is in hand (above), so the rule against copying Chronicle code
  here is retired. Decided by the owner 2026-11-29; merged the same day, and pushed once 1.0.0-rc.3, built from the
  two repositories, is out.
- **Assume a divorce from Chronicle and Kazarov.** Noktus is planned as its own project, not a part of either. Nothing in
  its design may rely on staying attached to them. Decided 2026-11-03.
- **1.0 ships with our modified Chronicle contained in it; after 1.0 it's replaced system by system.** The game code (the decompilation
  and Chronicle's port of it, on the `noktus` branch) is the bridge 1.0 plays through, under its authors' permission. After 1.0, each
  system moves to this project's own code (the host layer, and the game's systems through the frameworks), until nothing of Chronicle's
  is left. Decided 2026-11-23.
- **The renderer is written fresh.** Kazarov's code may be used where it helps, under its MIT terms with its notice kept.
  PS2-shaped code stays behind. Decided 2026-11-03.
- **Step 3 puts the boundary at the game's drawing functions** (`set2DSprite`, `MGDraw`, `MGFillBox`, `MGMoveImage`, `MGSetGs*`),
  rather than rewriting about 1,400 call sites. The renderer sees no PS2 concepts, but PS2 terms stay in the game's calls
  until they're moved or the game logic is replaced. **To be revisited when the decision about Chronicle has to be made.**
  Decided 2026-11-03.
- **`noktus` is based on the owner's `testing` branch,** to carry all of those improvements. Decided 2026-11-03.
- **Chronicle plugs in for now, as a bridge.** It's how the game runs while Noktus is built, for as long as that doesn't
  compromise the modernisation. Decided 2026-11-03.
- **GPU memory through AMD's Vulkan Memory Allocator** (MIT, header in `third_party/vma`): textures, meshes and pictures share large blocks
  instead of each taking its own from the driver. Decided 2026-11-10.

## Survey decisions

1. **Interiors' painted lighting.** Morning, evening and night textures act as baked lightmaps in Stage 1; real light
   only on characters and moving things. Revisit delighting or repainting in Stage 2.
2. **Faces and eyes (`__C`).** Light them, with a minimum brightness so expressions stay readable.
3. **Shadow length.** Real shadows from the real light. They can run longer than retail but not too long, and never so
   long that they look ugly or uncanny. Tune by eye, by limiting how low the sun gets.
4. **Light direction between presets.** A real sun arc with the presets' colours; sun fades out and moon fades in.
5. **Fires light dungeons,** bright enough to add ambiance and lighting, never so bright they ruin the scene's artistic
   intent. Small real lights with a limited radius.
6. **Painted fades to black at pit bases.** Keep as a dark multiply.
7. **`__T` plants and house parts.** Keep the flat look in Stage 1; foliage translucency in Stage 2.
8. **`_k` shade meshes.** Remove with `kage__*` once shadow maps exist, then check each map for lost contact shading.
9. **`__ANN` fog cards in d06.** Transparent cards in Stage 1; volumetrics later.
10. **`CHARA_AMBIENT` ground tints.** A colour value in Stage 1.
11. **Water.** The tint is water colour by depth, and real reflections get added.
12. **Dungeon map parts cast shadows,** with a check that rooms don't go too dark. **Only up to a height** (the owner, 2026-11-21, seeing only
    Toan cast: "chests and pillars ... keeping ceilings and overhangs out"): pillars, walls, chests and Atla cast below a height just above the
    player's head, and nothing above it does, so ceilings and overhangs never shade the floor (`MeshDraw::cast_up`, `cast_height`).
    A surface turned away from the sun takes none of its shadow there (the owner, 2026-12-09: plants' shadows striped Wise Owl Forest's ledge
    faces): the maps' smoothed normals light a ledge's face as if it faced the sun, and its shadow lookup ran back through rock that, above
    the cut, casts nothing, finding the plants standing behind it. Characters keep their own shadow past their shadow line (draw2d.frag,
    LinearLight).
    In Wise Owl Forest (the owner, 2026-12-09, seeing its trunks' shadows end square at the cut): a solid run of its map (one material's
    strips) reaching from below the cut to above it casts its whole height (`render::SetMapCastsTallWhole`, `MapCastsWhole`, each strip's box worked out as
    the visual is finished), under a sun no lower than 45 degrees there (not 27), so the trunks' shadows are whole and shorter and sun still
    reaches the floor between them; cards of leaves and the canopy, cut out or foliage, still cast nothing above the cut.
13. **Dungeons' and interiors' painted surfaces are lit by real light** (the owner, 2026-11-16, choosing "Light the painted surfaces" over darkening
    them by a fixed share), so real shadows fall on them as in the towns. This replaces decision 1's "real light only on characters and moving
    things" for interiors, and the dungeons' self-lit (`__C`) floors are lit too. Their look changes more: what's painted (interiors' furniture
    shadows) stays in the art under the real shadow until Stage 2's delighting.
14. **A soft contact shadow under characters' feet, always** (the owner, 2026-11-16), beside their real shadow, so a character under a faint or flat
    light still stands on the ground. Narrowed the same day on the owner's look ("there was still a contact shadow in the early morning and at
    night while there was still a regular shadow"): only where the real shadow isn't drawn, past the shadow distance or with no shadow map.
15. **Rivers and lakes become real water, their scrolling texture kept** as the surface's pattern (the owner, 2026-11-16): seen through by depth,
    with reflections, as the `CWater` surfaces are. Revised 2026-12-12 (the owner: its tiles' seams showed): lying flat, only the pattern's
    colour is kept (its smallest mip level, the picture's mean, at the same share), bending nothing; standing up, as a waterfall does, the
    pattern as it is (draw2d.frag's REFRACT). A pattern with no smaller levels (`DC_NOKTUS_MIPS=0`, under 8 texels, a drawn surface) still
    shows its tiles.
16. **Lamp and fire halos become a real light and a small blooming core** (the owner, 2026-11-16), in place of the artists' large flickering halo
    sprites; the drawn halo stays behind a switch to compare.
17. **Towns are drawn whole, always** (the owner, 2026-12-12, after a hill popped in walking Matataki): none of retail's culling of the towns'
    areas (only those the camera faced; walking, Matataki only the nearer of its west and east areas and its pieces within 1200 of the eye,
    Queens only its nearest area and any within 600). Every piece is drawn and the GPU clips what's off the screen, a piece off it still
    casting its shadow onto it. It cost 0.05 ms of GPU time a frame at most, in four towns at 1080p on the RTX 3070, and 0.2 ms of the game's
    time a tick at most (Queens). An event's own clip point
    (`_SET_CLIP_POINT`) is kept.

## Stage 2 direction

#### Material maps

See "Material map test" in `MoonSea/MoonSea-notes.md` for results.

- Generate per player from their own disc, driven by shipped recipes (JSON: texture or group, material type,
  strength). Recipes hold no art, so they can ship; generated maps are disc-derived and cannot.
- Output: glTF's normal map plus combined occlusion/roughness/metal.
- Needs real lights to show at all, and vertex tangents.
- Ambient occlusion is best computed from model geometry rather than from textures.

#### Other enhancements discussed

- Wind: `port/src/game/wind.cpp` and `cloth.cpp` are CPU side. Vertex sway for plants needs the shader.
- Enemy colour variants as material instances: shared textures, per-variant tint or gradient ramp and material
  settings. Saves artists drawing variants, and a gold enemy can really be metallic.

#### Ambient occlusion beyond the screen

Two baked layers under Stage 1's GTAO, as modern games layer it (the owner, 2026-11-16: "Yeah put both into Stage 2"). GTAO stays for whatever
moves and for where the layers meet. Both are made by the converter on the player's machine from their own disc, so what they make is
disc-derived and can't ship.

- **The world baked when converted.** Towns' and dungeon parts' fixed geometry gets its occlusion worked out once by ray casting, so it covers
  what GTAO can't see: what's off the screen, behind something, or on a wall seen edge-on. How it's stored (per vertex, a second set of UVs, or
  a volume per map) is to be chosen from the meshes' density. Interiors already have furniture shadows painted into their morning, evening
  and night textures (survey decision 1), so a bake there must not darken them twice. Judge each against the painted art.
- **Per-character AO, per vertex** (the owner, 2026-12-02, after Jeffie's measurements in issue 9; built, MODEL_FRAMEWORK.md "Occlusion from
  the shape"). Each character's and enemy's own creases (face under the hat's brim, folds, joints), so a character is no longer left out of
  its own occlusion as Stage 1 does. Not glTF's occlusion texture: most characters' uvs overlap or mirror (3 of 24 `chara/` models clean),
  and their triangles are small enough for per vertex to hold it. Baked in the rest pose, as games do. Real AO maps for the world come later
  on a second set of uvs, per part (issue 9's other calls); nothing here stands in their way.
- With GTAO on top, the darker of the two counts rather than their product, so the same corner isn't darkened twice. Like all
  occlusion, both darken every light that casts no real shadow (above).

#### Detail normal maps from ambientCG

A research option, not a decision, added 2026-11-06. ambientCG's 2,040 CC0 materials could give detail normal maps: a fine surface tiled over the original texture, so the art stays and only how it catches light changes, with nothing needing to line up. A recipe could name a material as well as a type, and being CC0 they could ship, with credit given though it isn't required. Whole replacements aren't the aim, since they'd change the art style. Matching could be suggested by comparing ambientCG's previews with the game's textures on the player's own machine, so nothing from the disc goes anywhere.

Needs per-pixel light, so step 7 comes first. Try one town by hand before building anything, and judge it beside the maps made from the disc. See "ambientCG" in `MoonSea/MoonSea-notes.md`.

#### Fire and smoke

Fire and smoke textures get replaced with proper particles, where that can be done. Decided 2026-11-03.

- Particles are generated by Noktus, so they hold no disc content and can ship.
- Fire stays emissive and additive, so it's a real highlight in HDR, and the real light from a fire can follow it.
- Stage 2. Decided 2026-11-03.
- **Visuals are decoupled from gameplay wherever modernising allows.** Today's `rand()` is one sequence shared by both, so fire's
  flicker (`fireomni.cpp`) takes numbers from gameplay's rolls, and what's on screen changes them. Effects get their own random
  numbers. Decided 2026-11-03.
- Particle count is a graphics setting. Low must still look the same as or better than Chronicle.

## Open questions

- **What a divorce can take from Chronicle.** Chronicle has no licence, so its code can't be copied into a distributed
  project without its authors' permission. The game code is also derived from the retail game, which a licence from
  them can't settle. Neither blocks work on this machine; both block distribution.
  On Discord (2026-09-29), asked by drkm43 about cloning to a private repo given the missing licence, Adubbz said "You can
  if you wanna" and "go for your life". That covers private clones, from one author. It isn't a licence to distribute,
  but it suggests asking for one would be well received.
  On 2026-11-04 the owner reported Adubbz's permission to base this work on theirs, with credit and no sale, and that Adubbz may step away from Chronicle for an unknown time. **Still open:** that speaks for
  Adubbz's own work. carrdylan52 has more commits than Adubbz, and others have real work there. MIT would let anyone sell what's in this repo, so copying Chronicle code here would break "can't be sold".
  Until the owner decides otherwise, nothing is copied from Chronicle.
  On 2026-11-23 the owner reported carrdylan52's approval on the same terms (use it, never sell it): the two largest authors' work, the
  decompilation most of all, is covered for distribution. The owner reported the same day that Jeffiest, Alessandro Suha, Thomas Cantwell
  and drkm9743 gave their permission when the project began. **So every Chronicle author's permission is in hand,** never to be sold; what
  no author can grant (the game code's derivation from the retail game) stays as it was. The owner's direction the same day: the sooner
  Chronicle is replaced by this project's own code, the better.
- Which of Kazarov's non-rendering parts to reuse and which to rewrite: platform and audio. **Audio decided** (the owner, 2026-11-14): rewritten
  in Noktus, under "Scope and stages". **Data decided** (the owner,
  2026-11-08): rewritten, not reused. A converter of Noktus's own replaces `dcdata` for unpacking the disc and converting
  its data, since Adubbz is folding `dcdata` into Kazarov and the less of Chronicle's and Kazarov's code this project
  uses the better. Written from what the disc's formats are, as with PCSX2: read for understanding, never copied. The
  launcher (planned in Chronicle's roadmap/LAUNCHER.md for now) calls it directly, and it has a command line too. One exception, the
  owner's (2026-11-28): Kazarov's table of the motions' English names is copied under its MIT licence (`third_party/kazarov`) and built
  into the converter, as the model stage names the clips by it.
- How Stage 1 gets compared with Chronicle. The UI parity harness (two builds, pixel compare from a save) is the
  likely starting point. Real lighting won't match pixel for pixel, so scenes using it need a "looks correct" check
  (same mood, brightness and colour, side by side), with exact comparison kept for everything else.
