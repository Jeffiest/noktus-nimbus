#!/usr/bin/env python3
"""Generates the High Detail Meshes pack's plants (docs/VEGETATION.md): every picture and model from the parameters and seeds here, so the
same run makes the same files. Writes into the pack's folder (port/datapacks/high_detail_meshes by default) and, with --gallery, a
preview of each plant beside the given folder."""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import numpy as np  # noqa: E402

from vegetation import gltf  # noqa: E402
from vegetation.trim import outlines  # noqa: E402
from vegetation.occlusion import bake  # noqa: E402
from vegetation.paint import Bark, Leaves, bark, leaf_clusters  # noqa: E402
from vegetation.palm import Blade, BroadLeaf, Frond, PalmCrown, Rosette, paint_blade, paint_broad_leaf, paint_frond, palm_crown, rosette  # noqa: E402
from vegetation.strand import (HangingMoss, IvyCards, IvyLeaf, IvyPatch, MossTress, Spray, TwistedVine, hanging_moss, ivy_cards, ivy_clusters, ivy_patch,  # noqa: E402
                               IvyCurtain, ivy_curtain, paint_ivy_leaves, paint_moss_tress, spray, twisted_vine)
from vegetation.canopy import CanopyPatch, canopy_patch, masses  # noqa: E402
from vegetation.tree import Crown, _tube, crown  # noqa: E402
from vegetation.props import Chain, Iron, Lashing, Log, Rope, Wood, chain, lashing, log, paint_iron, paint_log_end, paint_log_sides, paint_rope, rope_length  # noqa: E402
from vegetation.barkfield import BarkRelief, LichenLayer, MossLayer, paint_bark_relief, paint_lichen_layer, paint_moss_layer  # noqa: E402
from vegetation.photo import photo_picture  # noqa: E402
from vegetation.forest import ForestAtlas, ForestBark, ForestStone, Moss, paint_forest_atlas, paint_forest_bark, paint_forest_stone  # noqa: E402
from vegetation.colour import linear_to_srgb, srgb_to_linear  # noqa: E402

# Norune's and Matataki's round trunks' bark (the trunk and trunk_matataki props), their crowns' limbs in it too: the same relief, painted
# from the same seed (its noises the same at any size, its shading near it), so a limb leaves its trunk in the same bark.
NORUNE_BARK, NORUNE_BARK_SEED = BarkRelief(), 37
MATATAKI_BARK, MATATAKI_BARK_SEED = BarkRelief(light=(96, 86, 60), dark=(22, 19, 12)), 47
# Wise Owl Forest's great trees' bark (the forest_trunk and forest_branch props): long plates between deep, near-black furrows as the
# game's, the trunks' and their branches' painted alike, each matched to its own colour; its normal map shallower than its furrows, as the
# forest's lights from above flared on their walls in thin bright lines.
FOREST_BARK, FOREST_BARK_SEED = BarkRelief(plates=8, fissure=0.3, depth=0.06, light=(150, 138, 112), dark=(12, 10, 6), normal_depth=0.012), 53

# The percentiles (5, 10, 25, 50, 75, 90, 97) of the forest bark's brightness (sRGB 0 to 255, the mean of its channels) below its moss in
# the game's pictures, measured as their means are: the bark's spread, deep furrows and pale ridges, which a painting's is brought to.
FOREST_BARK_SPREAD = (10, 14, 23, 36, 55, 77, 100)
_SPREAD_AT = (5, 10, 25, 50, 75, 90, 97)


def paint_wood(seed: int, kind, size: int):
    """A crown's limbs' bark: a relief's (BarkRelief, a round trunk's) or the ridged bark's (Bark)."""
    return paint_bark_relief(seed, kind, size=size) if isinstance(kind, BarkRelief) else bark(seed, kind, size=size)

ROOT = Path(__file__).resolve().parents[2]
PACK = ROOT / 'port' / 'datapacks' / 'high_detail_meshes'

# Each kind: its leaves, bark, crown and seeds. Norune's broad-leaved trees, and its shrubs: a cone of smaller, darker leaves narrowing to a
# point on thin stems from the ground, as the game's own are, under the smaller plants' 1,000 triangles (trees may take 3,000).
KINDS = {
    # Matataki's single trees the game draws on one card each (the "ki5x" billboards seen in Georama, picture e02b02's first, the tree
    # house's distant trees the same picture): a whole tree, its trunk its own (the card's lower half), its crown broad and low above it,
    # standing as wide as the card both ways ("round"), in the picture's own greens, its trunk in Matataki's bark (LIMB_BARK_OF).
    'billboard_tree': {'leaves': Leaves(), 'bark': MATATAKI_BARK,
                       'crown': Crown(lobes=(8, 10), height=1.1, cards=600), 'trunk': (1.2, 0.18, 0.45), 'round': True,
                       'seeds': {'leaves': 41, 'bark': MATATAKI_BARK_SEED, 'crown': 47}},
    # Norune's trees (their crowns' limbs in their round trunks' bark, so they leave the trunk as one).
    'broadleaf': {'leaves': Leaves(), 'bark': NORUNE_BARK, 'crown': Crown(),
                  'seeds': {'leaves': 7, 'bark': NORUNE_BARK_SEED, 'crown': 11}},
    # Matataki's trees (the "ha" frames' cards over the "ki", "cube3" and "obj3" trunks, picture e02b02's fourth): one solid crown fitted
    # to the game's, broad at its foot and narrowing up it as the game's cone of cards does, its limbs grown from the game's trunk, in the
    # picture's own dark greens, its limbs in its round trunks' bark. (Laid card by card, as the forest's canopy, its masses stood out past
    # the crown at the cards' angles.)
    'matataki_tree': {'leaves': Leaves(), 'bark': MATATAKI_BARK,
                      'crown': Crown(lobes=(11, 12), lobe_size=(0.4, 0.56), height=1.3, base=0.0, cards=1020, cone=0.45, foot=6,
                                     foot_reach=0.68, heart=0.45, sides=4, steps=5),
                      'seeds': {'leaves': 61, 'bark': MATATAKI_BARK_SEED, 'crown': 67}},
    'shrub': {
        'leaves': Leaves(light=(62, 80, 40), dark=(18, 28, 12), vein=(76, 92, 50), length=(0.15, 0.21), width=0.48, per_twig=(13, 17),
                     forks=(3, 4), hue_spread=0.06, micro_shadow=0.5),
        'bark': Bark(light=(84, 72, 54), dark=(40, 33, 26), moss=(64, 76, 40), ridges=6),
        'crown': Crown(lobes=(7, 8), lobe_size=(0.4, 0.55), height=1.6, base=0.0, cards=280, card_size=(0.3, 0.42), limb_radius=0.02,
                       sides=4, steps=4, twig_sides=3, root=0.0, lobe_tone=(0.75, 1.0), cone=0.85),
        'seeds': {'leaves': 21, 'bark': 5, 'crown': 33},
        'leaf_size': 512,
    },
}

# Matataki's bushes: rounded domes of the game's own colours (its yellow-olive bushes, its olive hedges, its few dark ones), on stems from
# the ground.
_DOME = dict(lobes=(7, 9), lobe_size=(0.42, 0.6), height=0.85, base=0.0, cards=300, card_size=(0.32, 0.44), limb_radius=0.02, sides=4,
             steps=4, twig_sides=3, root=0.0, lobe_tone=(0.75, 1.0))
_SMALL_LEAVES = dict(length=(0.15, 0.21), width=0.48, per_twig=(13, 17), forks=(3, 4), hue_spread=0.06, micro_shadow=0.5)
KINDS['hedge'] = {'leaves': Leaves(light=(104, 116, 58), dark=(36, 46, 22), vein=(128, 136, 80), **_SMALL_LEAVES),
                  'bark': Bark(light=(84, 72, 54), dark=(40, 33, 26), moss=(64, 76, 40), ridges=6), 'crown': Crown(**_DOME),
                  'seeds': {'leaves': 51, 'bark': 5, 'crown': 53}, 'leaf_size': 512}
# Wise Owl Forest's bushes along its ledges: the same domes, of broader leaves, in the game's own dark blue-green (darker lobes, as the
# forest's light is bright on them).
KINDS['forest_bush'] = {'leaves': Leaves(light=(44, 78, 72), dark=(6, 16, 18), vein=(60, 90, 80), length=(0.22, 0.3), width=0.5,
                                         per_twig=(9, 12), forks=(3, 4), hue_spread=0.05, micro_shadow=0.5),
                        'bark': Bark(light=(84, 72, 54), dark=(40, 33, 26), moss=(64, 76, 40), ridges=6),
                        'crown': Crown(**{**_DOME, 'lobe_tone': (0.55, 0.85)}),
                        'seeds': {'leaves': 71, 'bark': 5, 'crown': 73}, 'leaf_size': 512}


# The desert towns' plants: a palm's crown of feathered fronds from a hub set on its trunk's top, and a rosette of stiff blades on the ground.
# Each frond or blade a shade of its own, which also tells it apart as it sways (sway.glsl's LeafMoved).
# Wise Owl Forest's floor: a fern's clump of the same fronds arching from the ground (no hub: no trunk under it), and a rosette of broad
# leaves; in the colours of the game's own pictures of them.
PALMS = {
    # The palms' crowns as broad umbrellas, as the game's are (the owner's report, 2026-12-13: ours read as small thin stars): fronds a
    # little wider and fuller, folded shallower, most arching out low and drooping well below the hub, few standing up; and laid a third
    # wider than the game's cards ("spread"), whose wide cards fill their box to its edge where a frond's tip is narrow.
    'palm': {'frond': Frond(leaflets=50, leaflet_width=0.022),
             'crown': PalmCrown(fronds=(18, 22), length=(1.0, 1.15), width=0.58, rise=(0.25, 0.85), droop=0.95, fold=0.25, shade=(0.75, 1.0)),
             'seeds': {'frond': 5, 'crown': 9}, 'hub': True, 'spread': 1.35},
    'fern': {'frond': Frond(light=(66, 88, 48), dark=(12, 26, 10), rib=(84, 100, 54), leaflets=20, leaflet_width=0.045, angle=0.65, droop=0.06,
                            pinnules=14, triangular=True, leaflet_jitter=0.12, roughness=0.8),
             'crown': PalmCrown(fronds=(7, 9), length=(0.9, 1.15), width=0.5, rise=(0.45, 0.95), droop=0.3, fold=0.15, segments=8, triangular=True,
                                shade=(0.6, 0.85)),
             'seeds': {'frond': 21, 'crown': 22}, 'hub': False},
}
ROSETTES = {
    'agave': {'blade': Blade(), 'rosette': Rosette(shade=(0.75, 1.0)), 'seeds': {'blade': 6, 'rosette': 4}},
    # Wise Owl Forest's tufts of grass on its floors: narrow blades fanning up from the ground, their tips curling over, in the game's own dark
    # grass green (its picture's blades average sRGB 58/70/40).
    'grass_tuft': {'blade': Blade(light=(96, 112, 70), dark=(12, 20, 9), edge=(110, 126, 80)),
                   'rosette': Rosette(blades=(16, 22), length=(0.7, 1.0), width=0.07, rise=(0.95, 1.45), curl=0.22, fold=0.4, shade=(0.7, 1.0)),
                   'seeds': {'blade': 21, 'rosette': 22}},
    'broad_leaf': {'leaf': BroadLeaf(light=(52, 88, 58), dark=(9, 22, 13), rib=(86, 116, 76)),
                   'rosette': Rosette(blades=(11, 14), length=(0.8, 1.0), width=0.26, rise=(1.0, 1.45), curl=0.1, fold=0.3, segments=6,
                                      shade=(0.7, 1.0)),
                   'seeds': {'blade': 31, 'rosette': 32}},
}


# Wise Owl Forest's strands, each a length laid along one of the game's strand cards (a rule's `each_card`), chains of them reading as one,
# each a higher-resolution version of the game's own card: its garlands strung across its rooms (a thin stem, tresses of Spanish moss hanging
# straight down from it), its leafy vines (pointed leaves alternating along a zigzag stem) and the twisted vines climbing its trunks (thin stems twisting,
# rosettes of narrow leaves); and the ivy on its trunks, a patch a card. In the colours of the game's own pictures of them.
STRANDS = {
    # Fewer tresses and tufts (the owner's, 2026-12-12: about 1,800 garland cards on floor 1 cost 0.59 ms as 15 tresses and 28 tufts each).
    'moss_strand': {'build': lambda seed: hanging_moss(seed, HangingMoss(shade=(0.6, 0.95), wisps=10, tufts=12)),
                    'leaf': lambda seed: paint_moss_tress(seed, MossTress(), size=256),
                    'seeds': {'leaf': 81, 'strand': 82}, 'bark': Bark(light=(52, 50, 24), dark=(18, 16, 6), moss=(46, 52, 20), ridges=3),
                    'hangs': True, 'sway': (0.02, 1)},
    'leafy_vine': {'build': lambda seed: spray(seed, Spray(leaves=18, leaf_length=(0.2, 0.34), leaf_width=0.4, angle=0.95, shade=(0.45, 0.85))),
                   'leaf': lambda seed: paint_broad_leaf(seed, BroadLeaf(light=(62, 112, 86), dark=(14, 34, 24), rib=(96, 140, 110), veins=6,
                                                                         pointed=0.85),
                                                         size=256),
                   'seeds': {'leaf': 83, 'strand': 84}, 'bark': Bark(light=(96, 86, 52), dark=(36, 30, 18), moss=(70, 84, 44), ridges=3),
                   'sway': (0.02, 1)},
    # In the forest's dark, moody tones (the owner, 2026-12-09): a dark woody stem with a mossy green one wound round it.
    'twisted_vine': {'build': lambda seed: twisted_vine(seed, TwistedVine()),
                     'leaf': lambda seed: paint_blade(seed, Blade(light=(40, 98, 78), dark=(8, 28, 22), edge=(64, 120, 96)), size=128),
                     'seeds': {'leaf': 85, 'strand': 86}, 'bark': Bark(light=(84, 60, 42), dark=(26, 18, 12), moss=(52, 66, 30), ridges=3),
                     'bark2': Bark(light=(62, 92, 40), dark=(16, 30, 12), moss=(74, 104, 44), ridges=4), 'sway': (0.015, 1)},
    # Cards of painted leaf groups rather than single leaves (the owner's, 2026-12-12: 40 leaves a patch cost 0.94 ms of the forest's floor).
    'ivy': {'build': lambda seed, leaf: ivy_cards(seed, IvyCards(), leaf.notes['rects']), 'cards': True,
            'leaf': lambda seed: ivy_clusters(paint_ivy_leaves(seed, IvyLeaf(light=(92, 118, 46), dark=(20, 34, 10), vein=(128, 146, 76)), size=256),
                                              seed + 1, shade=(0.5, 0.9)),
            'seeds': {'leaf': 87, 'strand': 88}, 'bark': Bark(light=(70, 62, 40), dark=(28, 24, 16), moss=(56, 70, 34), ridges=4),
            'sway': (0.012, 2), 'wraps': 1.4},  # round the trunk behind its card (the owner's option 3, 2026-12-10)
    # Matataki's ivy trailing from its eaves and over its fences (e02b05's first picture, its right half, the "tuta" cards) and the creeper
    # hanging over its houses and wells (e02t01's ninth, a copy in its yellow-olive): a curtain on each card, a mass of the ivy's painted
    # leaf clusters along its top and strands trailing down from it, the picture's dense top and trailing tendrils (its top row the
    # card's foot, as the game's pictures are laid).
    'ivy_curtain': {'build': lambda seed, leaf: ivy_curtain(seed, IvyCurtain(), leaf.notes['rects']), 'cards': True,
                    'leaf': lambda seed: ivy_clusters(paint_ivy_leaves(seed, IvyLeaf(light=(92, 118, 46), dark=(20, 34, 10), vein=(128, 146, 76)),
                                                                       size=256), seed + 1, shade=(0.5, 0.9)),
                    'seeds': {'leaf': 97, 'strand': 98}, 'bark': Bark(light=(70, 62, 40), dark=(28, 24, 16), moss=(56, 70, 34), ridges=4),
                    'sway': (0.015, 2)},
}


# Wise Owl Forest's canopy overhead: each of the game's round cards of small bright leaves a rounded mass of them the card's size
# (vegetation/canopy.py), laid on it as a strand is (each_card), in the colours of the game's picture of it.
CANOPIES = {
    # Fewer, larger cards (the owner's, 2026-12-12: the canopy cost 1.26 ms of Wise Owl Forest's floor at 1080p on an RTX 3070 as 260 small
    # cards a mass, stacked deep overhead; overdraw follows the cards' area, so fewer of it): 18 cards about three times the side, each a
    # heap of ten to thirteen of the same painted clusters a third of its height (canopy.masses), a leaf about as large in the world as before.
    'canopy': {'leaves': Leaves(light=(56, 100, 34), dark=(8, 22, 8), vein=(70, 110, 46), length=(0.13, 0.17), width=0.62, widest=0.45, tip=1.1,
                                per_twig=(18, 23), forks=(4, 5), hue_spread=0.07, micro_shadow=0.55),
               'patch': CanopyPatch(cards=18, card_size=(0.3, 0.4), lobe_tone=(0.65, 1.0)),
               'seeds': {'leaves': 91, 'patch': 92, 'masses': 93}, 'leaf_size': 512, 'mass_size': 1024, 'sway': (0.012, 2)},
}


def card_shapes(leaves, kind: dict) -> list | None:
    """Each of a leaf picture's cells' card outline, cut to its leaves (vegetation/trim.py), where the kind asks for it ('trim'): texels from
    0.3 alpha in, under the game's 0.5 cut-off, so filtering at the edge keeps what it shows. None asks it yet: measured on 2026-12-12
    (RTX 3070, 1080p), cards cut to 8-vertex outlines saved about 0.1 ms of the forest's ground pass but cost 0.25 ms in the sun's shadows,
    which draw each plant into several cascades, the cards' triangles tripled. To measure again once foliage has a depth pre-pass and casts
    from its far level."""
    if not kind.get('trim'):
        return None
    alpha = leaves.color[..., 3].astype(np.float32)
    alpha = alpha / 255.0 if alpha.max() > 1.0 else alpha
    return outlines(alpha, leaves.notes['rects'], cut=0.3)


def make_canopy(name: str, kind: dict, out: Path) -> dict:
    folder = out / 'vegetation' / name
    folder.mkdir(parents=True, exist_ok=True)
    leaves = leaf_clusters(kind['seeds']['leaves'], kind['leaves'], size=kind['leaf_size'])
    if 'masses' in kind['seeds']:
        leaves = masses(leaves, kind['seeds']['masses'], size=kind['mass_size'])
    mesh, note = canopy_patch(kind['seeds']['patch'], kind['patch'], leaves.notes['rects'], card_shapes(leaves, kind))
    baked_occlusion(mesh, leaves, keep_darker=True)
    materials = [gltf.Material('leaves', leaves, cutout=True, double_sided=True, foliage=True, transmission=0.35)]
    gltf.write(folder / 'crown.gltf', materials, [gltf.Level('lod0', [(mesh.arrays(), 0)])],
               markers=[('strand_sway', [kind['sway'][0], 0.0, 0.0], float(kind['sway'][1]))])
    return {'lod0': note}


def make_strand(name: str, kind: dict, out: Path) -> dict:
    folder = out / 'vegetation' / name
    folder.mkdir(parents=True, exist_ok=True)
    leaf = kind['leaf'](kind['seeds']['leaf'])
    # A kind of cluster cards lays them on its picture's cells.
    leaves, stems, note = kind['build'](kind['seeds']['strand'], leaf) if kind.get('cards') else kind['build'](kind['seeds']['strand'])
    stems = stems if isinstance(stems, list) else [stems]
    barks = [kind['bark']] + ([kind['bark2']] if 'bark2' in kind else [])
    baked_occlusion(leaves, leaf)
    materials = [gltf.Material('leaves', leaf, cutout=True, double_sided=True, foliage=True, transmission=0.3)]
    materials += [gltf.Material('stem' if i == 0 else f'stem{i + 1}', bark(kind['seeds']['strand'] + i, barks[min(i, len(barks) - 1)], size=256), cutout=False,
                                double_sided=False) for i in range(len(stems))]
    # A garland's moss hangs straight down the world however its card lies ("hangs"); its leaves sway, each of itself, by a share of its
    # card's length, its picture of so many cells each way ("strand_sway").
    markers = [('hangs', [0.0, 0.0, 0.0], 1.0)] if kind.get('hangs') else []
    # Thin as it is: kept out of ambient occlusion's depth, which takes it for a wall ("thin").
    markers += [('thin', [0.0, 0.0, 0.0], 1.0)]
    markers += [('strand_sway', [kind['sway'][0], 0.0, 0.0], float(kind['sway'][1]))] if 'sway' in kind else []
    markers += [('wraps', [0.0, 0.0, 0.0], float(kind['wraps']))] if 'wraps' in kind else []
    gltf.write(folder / 'crown.gltf', materials, [gltf.Level('lod0', [(leaves.arrays(), 0)] + [(s.arrays(), i + 1) for i, s in enumerate(stems)])],
               markers=markers or None)
    return {'lod0': {'triangles': note['triangles']}}


# How much of the light a crown's leaf takes where a ray of its bake passes it: a crown's leaves are thin, and a crown baked as solid
# turned dull and dark on the outside (the forest's bushes, 2026-12-09).
CROWN_LEAF_OPACITY = 0.6


def baked_occlusion(mesh, picture, keep_darker: bool = False) -> None:
    """Its vertices' occlusion baked from its own leaves (vegetation/occlusion.py), in place of the generator's estimate; keep_darker, the
    darker of the two (a crown's estimate keeps its heart darker than any ray sees it, its depth seen through its gaps)."""
    arrays = mesh.arrays()
    alpha = np.asarray(picture.color)[..., 3]
    # A crown's rays about each leaf's normal (out of the crown), its thin leaves letting some light through; the strip plants' up into the sky.
    baked = bake(arrays['POSITION'], arrays['indices'], arrays['TEXCOORD_0'], alpha, normals=arrays['NORMAL'] if keep_darker else None,
                 opacity=CROWN_LEAF_OPACITY if keep_darker else 1.0)
    if keep_darker:
        baked = np.minimum(baked, np.asarray(mesh.occlusion, np.float32))
    mesh.occlusion = [float(o) for o in baked]


def make_palm(name: str, kind: dict, out: Path) -> dict:
    folder = out / 'vegetation' / name
    folder.mkdir(parents=True, exist_ok=True)
    frond = paint_frond(kind['seeds']['frond'], kind['frond'], size=512)
    materials = [gltf.Material('fronds', frond, cutout=True, double_sided=True, foliage=True, transmission=0.35)]
    levels, notes = [], {}
    for level in (0, 1):
        mesh, note = palm_crown(kind['seeds']['crown'], kind['crown'], level)
        baked_occlusion(mesh, frond)
        levels.append(gltf.Level(f'lod{level}', [(mesh.arrays(), 0)]))
        notes[f'lod{level}'] = {'leaf_triangles': note['triangles']}
    # Its fronds are strips from its origin, each swaying of itself ("leaves").
    gltf.write(folder / 'crown.gltf', materials, levels,
               markers=([('hub', [0.0, 0.0, 0.0], 1.0)] if kind['hub'] else []) + [('leaves', [0.0, 0.0, 0.0], 1.0)] +
               ([('spread', [0.0, 0.0, 0.0], kind['spread'])] if 'spread' in kind else []))
    return notes


def make_rosette(name: str, kind: dict, out: Path) -> dict:
    folder = out / 'vegetation' / name
    folder.mkdir(parents=True, exist_ok=True)
    blade = paint_broad_leaf(kind['seeds']['blade'], kind['leaf'], size=512) if 'leaf' in kind else paint_blade(kind['seeds']['blade'], kind['blade'], size=256)
    materials = [gltf.Material('blades', blade, cutout=True, double_sided=True, foliage=True, transmission=0.25)]
    levels, notes = [], {}
    for level in (0, 1):
        mesh, note = rosette(kind['seeds']['rosette'], kind['rosette'], level)
        baked_occlusion(mesh, blade)
        levels.append(gltf.Level(f'lod{level}', [(mesh.arrays(), 0)]))
        notes[f'lod{level}'] = {'leaf_triangles': note['triangles']}
    gltf.write(folder / 'crown.gltf', materials, levels, markers=[('leaves', [0.0, 0.0, 0.0], 1.0)])
    return notes


def make(name: str, kind: dict, out: Path) -> dict:
    folder = out / 'vegetation' / name
    folder.mkdir(parents=True, exist_ok=True)
    leaves = leaf_clusters(kind['seeds']['leaves'], kind['leaves'], size=kind.get('leaf_size', 1024))
    wood = paint_wood(kind['seeds']['bark'], kind['bark'], 512)
    materials = [
        gltf.Material('leaves', leaves, cutout=True, double_sided=True, foliage=True, transmission=0.35),
        gltf.Material('bark', wood, cutout=False, double_sided=False),
    ]
    # Each level's leaves (lodN) and limbs (lodN_limbs) apart: where the game's own tree has a trunk, its limbs are grown from the trunk's
    # tips to the lobes (the "lobe" markers) in their place.
    levels = []
    notes = {}
    for level in (0, 1):
        leaf_mesh, limb_mesh, note = crown(kind['seeds']['crown'], kind['crown'], leaves.notes['rects'], level, card_shapes(leaves, kind))
        trunk_mesh = None
        if 'trunk' in kind:
            # A whole tree where the game draws one on a card (a billboard): its own trunk from the ground up into the crown, leaning a
            # little, flaring at its foot, in the limbs' bark; a part of lodN itself, so the tree's box (which the game fits to the card's)
            # holds it.
            from vegetation.mesh import Mesh
            trunk_mesh = Mesh()
            height, radius, top = kind['trunk']
            rng = np.random.default_rng(kind['seeds']['crown'] + 77)
            lean = rng.normal(0.0, 0.03, 2)
            steps = 6 if level == 0 else 3
            points = [np.array([lean[0] * i / steps * height, -height + (height + top) * i / steps, lean[1] * i / steps * height]) for i in range(steps + 1)]
            radii = [radius * (1.35 - 0.35 * min(i / 2.0, 1.0)) * (1.0 - 0.15 * i / steps) for i in range(steps + 1)]
            _tube(trunk_mesh, points, radii, 8 if level == 0 else 5, [0.0] * (steps + 1), [0.75 + 0.25 * i / steps for i in range(steps + 1)])
        baked_occlusion(leaf_mesh, leaves, keep_darker=True)
        levels.append(gltf.Level(f'lod{level}', [(leaf_mesh.arrays(), 0)] + ([(trunk_mesh.arrays(), 1)] if trunk_mesh else [])))
        levels.append(gltf.Level(f'lod{level}_limbs', [(limb_mesh.arrays(), 1)]))
        notes[f'lod{level}'] = note
    markers = [('lobe', at, size) for at, size in notes['lod0']['lobes']]
    # Standing as wide as its card both ways where the game draws it on one flat card (a billboard), whichever way the card faces.
    markers += [('round', [0.0, 0.0, 0.0], 1.0)] if kind.get('round') else []
    gltf.write(folder / 'crown.gltf', materials, levels, markers=markers)
    return notes


# Props: what the game draws that isn't a plant, each a model of its own in props/<name>/model.gltf, its material painted in the colours
# of the game's own picture of it (GAME_PROP_MEAN), built at its budget (qa.py's ROLES).
PROPS = {
    # The iron chains hanging from the Dark Genie's castle (sub-map s14 and the title's demo), each a card of the game's: laid along it
    # (each_card), its 34 links as its picture draws them.
    # Thin as it is ("thin"): kept out of ambient occlusion's depth.
    'chain': {'build': lambda seed: (lambda mesh, note: ([mesh], note))(*chain(seed, Chain())),
              'materials': [('iron', lambda seed: paint_iron(seed, Iron()))], 'seeds': {'shape': 3, 'paint': 5},
              'markers': [('thin', [0.0, 0.0, 0.0], 1.0)]},
    # Norune's fences round its houses (each house's "saku" or "dodai" frame: boards for rails and posts), a pole rule laying a rough round
    # log along each board and post as thick as it, rope lashed round each post where a rail meets it ("lashing"): a split-rail fence of
    # weathered poles (the owner's reference, 2026-12-12); a section of two rails, a post and two lashings about 320 triangles, under the
    # owner's 400.
    'fence_log': {'build': lambda seed: (lambda sides, ends, note: ([sides, ends], note))(*log(seed, Log())),
                  'materials': [('wood', lambda seed: paint_log_sides(seed, Wood())), ('end', lambda seed: paint_log_end(seed, Wood())),
                                ('rope', lambda seed: paint_rope(seed, Rope()))],
                  'extra_levels': [('lashing', lambda seed: lashing(seed, Lashing())[0], 2)],
                  'seeds': {'shape': 7, 'paint': 9}},
    # Norune's rail fences the game draws flat (the "nuki" cards round the mayor's grounds and the like, picture e01t01's fifteenth: two
    # rails between two posts on each card), each card made poles (its "rail" and "post" markers: the picture's rails at 24% and 71% of the
    # way up the card, an eighth of its height thick, a post at each end) and laid with the same rough logs and lashings.
    'rail_fence': {'build': lambda seed: (lambda sides, ends, note: ([sides, ends], note))(*log(seed, Log())),
                   'materials': [('wood', lambda seed: paint_log_sides(seed, Wood())), ('end', lambda seed: paint_log_end(seed, Wood())),
                                 ('rope', lambda seed: paint_rope(seed, Rope()))],
                   'extra_levels': [('lashing', lambda seed: lashing(seed, Lashing())[0], 2)],
                   'markers': [('rail', [0.24, 0.0, 0.0], 0.065), ('rail', [0.71, 0.0, 0.0], 0.065), ('post', [0.0, 0.0, 0.0], 0.07),
                               ('post', [0.0, 1.0, 0.0], 0.07)],
                   'seeds': {'shape': 11, 'paint': 13}},
    # Matataki's rope handrails up its stairs (the "ka" frames' cards of a hanging rope, picture e02t01's third): each card a rope hung
    # from its top corners, sagging 83% of the way down it as the picture's arch does ("sag"), a thirtieth of its width thick, eight lengths
    # of rope (96 triangles a card), its twist in the picture (more wraps along it than a lashing's).
    'rope_rail': {'build': lambda seed: (lambda mesh, note: ([mesh], note))(*rope_length()),
                  'materials': [('rope', lambda seed: paint_rope(seed, Rope(wraps=8)))],
                  'markers': [('sag', [0.83, 0.0, 0.0], 0.03), ('thin', [0.0, 0.0, 0.0], 1.0)],
                  'seeds': {'shape': 17, 'paint': 19}},
    # Matataki's rope handrails the game draws as strips of rope (picture e02t01's third, its top left: Pao's stairs, the "kusari" frames,
    # the barrels' and torches' ropes): a length of rope along each strip ("rail" at its middle), six tenths of its width across,
    # the game's strips already hanging in a sag.
    'rope_strand': {'build': lambda seed: (lambda mesh, note: ([mesh], note))(*rope_length()),
                    'materials': [('rope', lambda seed: paint_rope(seed, Rope(wraps=8)))],
                    'markers': [('rail', [0.5, 0.0, 0.0], 0.3), ('thin', [0.0, 0.0, 0.0], 1.0)],
                    'seeds': {'shape': 23, 'paint': 29}},
    # The trees' trunks and branches the game draws as a few flat sides (Norune's "miki" frames), a trunk rule rounding each into a tube
    # of twelve sides as thick as it is at each height, in our own bark (BarkRelief: painted from a relief of furrows and plates, its
    # colour, normal map and occlusion from it), tiled at its real size ("bark_tile": a side of it 7 units, 70 cm, round and up), and
    # skirted in moss as the game's trunks are mossy at their feet (MossLayer, a cut-out layer of its own over the bark, its second
    # material: "moss", up to 9 units above the tree's foot, standing 0.08 off the bark). Its mesh, a short length of tube, is never drawn.
    # Wise Owl Forest's rocks (the "st" frames' piles, the left half of the game's d02b10), a rock rule making each finer, its own uvs laid
    # on this material, our own mossy stone (ForestStone), not the game's atlas. Its mesh, a short length of tube, is never drawn.
    'rock': {'build': lambda seed: (lambda mesh, note: ([mesh], note))(*rope_length()),
             'materials': [('stone', lambda seed: paint_forest_stone(seed, ForestStone()))],
             # The game's two rock pictures' brightness percentiles (_SPREAD_AT), as FOREST_BARK_SPREAD's are measured.
             'spread': (6, 11, 22, 39, 60, 84, 110),
             'seeds': {'shape': 41, 'paint': 43}},
    # Matataki's trees' trunks (the "ki", "cube3" and "obj3" frames on the tree house's bark strip, e02b02's fourth, u 0 to 0.125, v 0 to
    # 0.5), a trunk rule rounding each up to where it parts into the branches inside its crown: our own bark as Norune's, darker and lower
    # in contrast, its moss greener.
    'trunk_matataki': {'build': lambda seed: (lambda mesh, note: ([mesh], note))(*rope_length()),
                       'materials': [('bark', lambda seed: paint_bark_relief(seed, MATATAKI_BARK)),
                                     ('moss', lambda seed: paint_moss_layer(seed, MossLayer(moss=(70, 92, 34), dark=(16, 24, 8))))],
                       'cutout': {'moss'},
                       # Its trunks some three times as thick as Norune's: its bark's plates and its moss larger.
                       'markers': [('bark_tile', [0.0, 0.0, 0.0], 14.0), ('moss', [20.0, 1.0, 0.0], 0.15)],
                       'seeds': {'shape': 45, 'paint': MATATAKI_BARK_SEED}},
    # Wise Owl Forest's great trees, the map's own trunks (the game's d02b01 and d02b02) and branches (d02b09's lower left quarter), a bark
    # rule making each finer and laying this bark on it at its real size ("bark_tile": 20 units, 2 m, a side), and its moss over it where
    # the game's pictures have it (the rule's moss), a cut-out layer of the game's fine yellow-olive moss, its second material, 0.15 off
    # the bark (the "moss" marker; its x unused). Its mesh, a short length of tube, is never drawn.
    'forest_trunk': {'build': lambda seed: (lambda mesh, note: ([mesh], note))(*rope_length()),
                     'materials': [('bark', lambda seed: paint_bark_relief(seed, FOREST_BARK)),
                                   ('moss', lambda seed: paint_moss_layer(seed, MossLayer(moss=(150, 156, 44), dark=(30, 32, 8), cover=0.7)))],
                     'cutout': {'moss'},
                     'spread': FOREST_BARK_SPREAD,
                     'markers': [('bark_tile', [0.0, 0.0, 0.0], 20.0), ('moss', [1.0, 1.0, 0.0], 0.15)],
                     'seeds': {'shape': 49, 'paint': FOREST_BARK_SEED}},
    'forest_branch': {'build': lambda seed: (lambda mesh, note: ([mesh], note))(*rope_length()),
                      'materials': [('bark', lambda seed: paint_bark_relief(seed, FOREST_BARK)),
                                    ('moss', lambda seed: paint_moss_layer(seed, MossLayer(moss=(150, 156, 44), dark=(30, 32, 8), cover=0.7)))],
                      'cutout': {'moss'},
                      'spread': FOREST_BARK_SPREAD,
                      'markers': [('bark_tile', [0.0, 0.0, 0.0], 20.0), ('moss', [1.0, 1.0, 0.0], 0.15)],
                      'seeds': {'shape': 49, 'paint': FOREST_BARK_SEED}},
    # Moss grown over Matataki's signs (the owner's item 10, and the owner's reference of 2026-12-13: a carpet of moss on the wood, hanging
    # only where it would hang free), an overgrown rule laying it over each sign's board from its top down, the game's board and its
    # lettering kept: the trunks' carpet of moss (MossLayer) in the green of Matataki's trunks' mossy feet, down 2.5 units (25 cm) from
    # the top (the "moss" marker's x; its picture a side of that), 0.05 off the wood. Its mesh, a short length of tube, is never drawn.
    'sign_moss': {'build': lambda seed: (lambda mesh, note: ([mesh], note))(*rope_length()),
                  'materials': [('moss', lambda seed: paint_moss_layer(seed, MossLayer(moss=(70, 92, 34), dark=(16, 24, 8))))],
                  'cutout': {'moss'},
                  'markers': [('moss', [2.5, 0.0, 0.0], 0.05)],
                  'seeds': {'shape': 51, 'paint': 53}},
    # Moss over Matataki's eaves and down its walls' tops, decks' edges and rails (e02t01's third picture, u 0 to 0.5, v 0.286 to 0.75, the
    # "jungle" cards of moss the game hangs there, thick at their tops and running out down them), a mat rule laying it on each card from
    # its top down its whole height in place of the game's: the trunks' carpet of moss (MossLayer) in the picture's yellow-olive, 0.05 off
    # it (the "moss" marker; its x unused). Its mesh, a short length of tube, is never drawn.
    'moss_mat': {'build': lambda seed: (lambda mesh, note: ([mesh], note))(*rope_length()),
                 'materials': [('moss', lambda seed: paint_moss_layer(seed, MossLayer(moss=(150, 150, 60), dark=(30, 30, 10))))],
                 'cutout': {'moss'},
                 'markers': [('moss', [1.0, 0.0, 0.0], 0.05)],
                 'seeds': {'shape': 55, 'paint': 57}},
    # Queens' and Muska Lacka's palms' trunks (the game's few-sided prisms on its trunk strips: e03b01's eighth, u 0.75 to 1; e04b01's fourth,
    # its right half; their copies in s09, s33 and s17), a trunk rule rounding each into a tube in a photographed palm's bark (the owner's
    # choice, 2026-12-13: Poly Haven's Palm Tree Bark, CC0, sources/palm_tree_bark), laid at its real size: 13 units (1.3 m) round
    # ("bark_tile") and 26 up ("bark_tile_up"); its colour matched to each town's trunks (GAME_PROP_MEAN). No moss: a desert's and a
    # harbour's. Its mesh, a short length of tube, is never drawn.
    'palm_trunk_coconut': {'build': lambda seed: (lambda mesh, note: ([mesh], note))(*rope_length()),
                           'materials': [('bark', lambda seed: photo_picture('palm_tree_bark'))],
                           'markers': [('bark_tile', [0.0, 0.0, 0.0], 13.0), ('bark_tile_up', [0.0, 0.0, 0.0], 26.0)],
                           'seeds': {'shape': 63, 'paint': 65}},
    'palm_trunk_date': {'build': lambda seed: (lambda mesh, note: ([mesh], note))(*rope_length()),
                        'materials': [('bark', lambda seed: photo_picture('palm_tree_bark'))],
                        'markers': [('bark_tile', [0.0, 0.0, 0.0], 13.0), ('bark_tile_up', [0.0, 0.0, 0.0], 26.0)],
                        'seeds': {'shape': 67, 'paint': 69}},
    # Lichen at the Demon Shaft's walls' and pillars' feet (the owner, 2026-12-13: lichen rather than grass), a fringe rule laying it over
    # each of its grass cards in their place from the picture's foot, the dense edge, up the band: foliose rosettes of rounded lobes in
    # patches on the stone (LichenLayer), in the picture's grey-green, 0.04 off the card (the "moss" marker; its x unused). Its mesh, a
    # short length of tube, is never drawn.
    'lichen_fringe': {'build': lambda seed: (lambda mesh, note: ([mesh], note))(*rope_length()),
                      'materials': [('lichen', lambda seed: paint_lichen_layer(seed, LichenLayer()))],
                      'cutout': {'lichen'},
                      'markers': [('moss', [1.0, 0.0, 0.0], 0.04)],
                      'seeds': {'shape': 71, 'paint': 73}},
    'trunk': {'build': lambda seed: (lambda mesh, note: ([mesh], note))(*rope_length()),
              'materials': [('bark', lambda seed: paint_bark_relief(seed, NORUNE_BARK)), ('moss', lambda seed: paint_moss_layer(seed, MossLayer()))],
              'cutout': {'moss'},
              'markers': [('bark_tile', [0.0, 0.0, 0.0], 7.0), ('moss', [9.0, 1.0, 0.0], 0.08)],
              'seeds': {'shape': 31, 'paint': NORUNE_BARK_SEED}},
}


def make_prop(name: str, kind: dict, out: Path) -> dict:
    folder = out / 'props' / name
    folder.mkdir(parents=True, exist_ok=True)
    meshes, note = kind['build'](kind['seeds']['shape'])
    pictures = [paint(kind['seeds']['paint'] + i) for i, (_, paint) in enumerate(kind['materials'])]
    if 'spread' in kind:
        # Its first picture's brightness brought to the game's spread (match_spread) before its mean is matched (GAME_PROP_MEAN).
        match_spread(pictures[0].color[..., :3], kind['spread'])
    materials = [gltf.Material(name, picture, cutout=name in kind.get('cutout', ()), double_sided=False) for (name, _), picture in zip(kind['materials'], pictures)]
    levels = [gltf.Level('lod0', [(mesh.arrays(), i) for i, mesh in enumerate(meshes)])]
    # Other nodes the rule places itself (a pole rule's "lashing"), each its mesh and its material.
    levels += [gltf.Level(node, [(build(kind['seeds']['shape']).arrays(), material)]) for node, build, material in kind.get('extra_levels', [])]
    gltf.write(folder / 'model.gltf', materials, levels, markers=kind.get('markers'))
    return {'lod0': {'triangles': note['triangles']}}


# The mean colour of the game's own picture of each prop (sRGB, its opaque texels'), measured from the disc's pictures and kept here as
# numbers, as GAME_LEAF_MEAN's are.
GAME_PROP_MEAN = {
    'chain': ('model_iron_color.png', (86, 84, 77)),  # the castle's chain picture (s1401's second, its strip of links)
    # Norune's house picture (e01t01's eighth), the beam's band its fences' boards show, (94, 72, 51), darkened by the fifth more that round
    # logs read on the screen in the sun than the game's flat boards (measured side by side, 2026-12-12), so the fence keeps its dark tone.
    'fence_log': ('model_wood_color.png', (77, 59, 42)),
    # Norune's trunks' bark: its band of its tree picture (e01t01's seventeenth, u 0 to 0.5 and v 0.355 to 0.485) between its mossy foot
    # and its last eighth, the crown's shade, which the renderer casts.
    'trunk': ('model_bark_color.png', (106, 92, 68)),
    # The forest's rocks: the mean of the game's two rock pictures (d02b10's left half).
    'rock': ('model_stone_color.png', (40, 48, 44)),
    # Matataki's trunks' bark strip between its mossy foot and its last quarter, the crown's shade.
    'trunk_matataki': ('model_bark_color.png', (45, 38, 23)),
    # The flat fence's picture (e01t01's fifteenth, its rails' and posts' opaque texels), (35, 29, 12), darkened as fence_log's is.
    'rail_fence': ('model_wood_color.png', (29, 24, 10)),
    # Wise Owl Forest's trunks' bark, the game's d02b01's and d02b02's below their moss (their last third), and its branches' (d02b09's lower
    # left quarter, either side of its strip of moss).
    'forest_trunk': ('model_bark_color.png', (52, 44, 26)),
    'forest_branch': ('model_bark_color.png', (43, 34, 21)),
    'sign_moss': ('model_moss_color.png', (47, 61, 26)),  # no picture of its own: the moss on Matataki's trunks' feet, as trunk_matataki's
    'moss_mat': ('model_moss_color.png', (85, 84, 37)),
    # The Demon Shaft's grass picture's lower half, its opaque texels (60, 69, 48), a little darker: lit in the shaft's warm light over the
    # game's dark painting, the owner's look of 2026-12-13 took a sage (80, 90, 64) down to this, its wall about as dark as the game's, and
    # then about 5% greener.
    'lichen_fringe': ('model_lichen_color.png', (54, 66, 44)),  # e02t01's third picture's moss over the eaves, its opaque texels
    # The palms' trunk strips between the crown's green at their tops and the shade painted at their feet (v 0.15 to 0.8).
    'palm_trunk_coconut': ('model_bark_color.png', (180, 165, 130)),
    'palm_trunk_date': ('model_bark_color.png', (194, 176, 129)),
    'rope_rail': ('model_rope_color.png', (79, 70, 54)),  # the hanging rope's arch (e02t01's third, its bottom left), its opaque texels
    'rope_strand': ('model_rope_color.png', (96, 93, 77)),  # the rope strips (e02t01's third, its top left), their opaque texels
}


# The crowns whose limbs are in a round trunk's bark (NORUNE_BARK, MATATAKI_BARK), their bark picture matched to that trunk's colour
# (GAME_PROP_MEAN), so a limb leaving its trunk is the trunk's colour; and Matataki's billboard tree, its own trunk Matataki's bark (the
# billboard's trunk, (27, 21, 9), is darker for the crown's shade painted on it, which the renderer casts on ours).
LIMB_BARK_OF = {'broadleaf': 'trunk', 'matataki_tree': 'trunk_matataki', 'billboard_tree': 'trunk_matataki'}


# A prop's other pictures' colours (sRGB, their opaque texels' mean), as GAME_PROP_MEAN's first: the trunks' moss, the game's trunks' mossy
# feet in their pictures.
GAME_PROP_OTHERS = {
    'trunk': [('model_moss_color.png', (110, 118, 51))],
    'trunk_matataki': [('model_moss_color.png', (47, 61, 26))],
    # The forest's moss, the game's bark pictures' mossy texels (d02b01's and d02b02's band, d02b09's strip: those yellower than nine in
    # ten of the bark's, about half the band's and most of the strip's).
    'forest_trunk': [('model_moss_color.png', (66, 67, 21))],
    'forest_branch': [('model_moss_color.png', (65, 67, 20))],
}


# The leaves' colour of the game's own card each Wise Owl Forest plant stands in for: its opaque texels' mean (sRGB), measured from the
# disc's pictures on 2026-12-10 and kept here as numbers. Each plant's leaf picture is scaled to it (match_game_colours), keeping its painted
# variation, so a plant is the game's green rather than the generator's brighter, bluer one (the owner's look, 2026-12-10). The vines and the
# moss keep the colours the owner chose for them.
GAME_LEAF_MEAN = {
    'fern': ('crown_fronds_color.png', (46, 60, 33)),
    'broad_leaf': ('crown_blades_color.png', (58, 69, 29)),
    'grass_tuft': ('crown_blades_color.png', (56, 69, 37)),
    'forest_bush': ('crown_leaves_color.png', (33, 45, 33)),
    'ivy': ('crown_leaves_color.png', (43, 58, 22)),
    'leafy_vine': ('crown_leaves_color.png', (62, 88, 57)),
    'canopy': ('crown_leaves_color.png', (21, 48, 7)),
    'billboard_tree': ('crown_leaves_color.png', (73, 101, 59)),  # the billboard's crown, its picture's opaque texels below its trunk
    'matataki_tree': ('crown_leaves_color.png', (32, 42, 23)),  # its crown's two regions of e02b02's fourth
    'ivy_curtain': ('crown_leaves_color.png', (39, 56, 23)),  # Matataki's trailing ivy, e02b05's first picture's right half
}

# Plants whose leaves' colour is our own, as first painted (no card of the game's to match), kept as numbers so the owner's shade
# (OWNER_LEAF_SHADE) can be laid on them as on the matched ones.
OWN_LEAF_MEAN = {
    'broadleaf': ('crown_leaves_color.png', (51.5, 71.7, 30.7)),  # Norune's crowns
    'moss_strand': ('crown_leaves_color.png', (47.2, 63.3, 33.2)),  # Wise Owl Forest's hanging moss, the owner's choice of colour
}

# Every plant whose leaf picture is matched to a colour (match_game_colours, qa.py).
LEAF_MEAN = {**GAME_LEAF_MEAN, **OWN_LEAF_MEAN}

# The owner's shade on a plant's colour (LEAF_MEAN), its target's sRGB times this (2026-12-12): Norune's and Matataki's trees' leaves a
# twentieth brighter ("just a little too dark"); Wise Owl Forest's hanging moss a tenth darker, nearer the original's.
OWNER_LEAF_SHADE = {'broadleaf': 1.05, 'matataki_tree': 1.05, 'billboard_tree': 1.05, 'moss_strand': 0.9}


def leaf_target(name: str) -> tuple:
    """The colour a plant's leaf picture is matched to (LEAF_MEAN), in the owner's shade (OWNER_LEAF_SHADE), as sRGB 0 to 255."""
    return tuple(min(255.0, c * OWNER_LEAF_SHADE.get(name, 1.0)) for c in LEAF_MEAN[name][1])


# Places whose own picture of a plant paints it in other colours, each its card's opaque texels' mean (sRGB), measured as GAME_LEAF_MEAN's
# were (2026-12-12). Each a copy of the plant's glTF, crown_<place>.gltf, sharing its mesh and its normal and ORM pictures, its leaf picture
# its own (the plant's, scaled to the place's colour as match_game_colours scales it): the rules name it as they name crown.gltf.
GAME_LEAF_PLACES = {
    # The tree house of the title's demo and of sub-maps s01 and s47: the same crowns as Wise Owl Forest's, painted greyer; its ferns a
    # brighter, yellower green.
    # Matataki's grass tufts on its roofs, rocks and ledges (e02t01's third picture, its kusa, kame, ho and ie cards), its yellow tussock grass.
    # The Treant's grove (sub-map s03 alive, s23 withered): the forest's atlas laid out alike (s0302's and s2302's third pictures), its canopy
    # brighter alive, every plant in the withered grove's browns; its grass clumps (s0301's and s2301's fourth pictures) a grass tuft.
    'canopy': {'tree_house': (37, 48, 26), 'treant': (46, 75, 13), 'withered': (57, 47, 35)},
    'fern': {'tree_house': (58, 84, 8), 'withered': (63, 51, 38)},
    'broad_leaf': {'withered': (49, 40, 30)},
    'forest_bush': {'withered': (43, 37, 26)},
    'leafy_vine': {'withered': (72, 63, 42)},
    'ivy': {'withered': (53, 44, 33)},
    'grass_tuft': {'treant': (46, 52, 24), 'withered': (49, 43, 29), 'matataki': (119, 117, 25)},
    'ivy_curtain': {'creeper': (86, 85, 38)},  # Matataki's creeper over its houses and wells, e02t01's ninth, u 0.25 to 0.5, v 0.5 to 1
    'moss_strand': {'treant': (56, 63, 17), 'withered': (54, 44, 33)},
    # Its second stem painted green, made dry brown too: a withered vine's stems show more than its leaves.
    'twisted_vine': {'withered': ((67, 55, 41), (), {'crown_stem2_color.png': (62, 52, 38)})},
}

# The leaf picture of a plant whose own colours are the owner's (not GAME_LEAF_MEAN's), for its places' copies.
GAME_LEAF_FILE = {'moss_strand': 'crown_leaves_color.png', 'twisted_vine': 'crown_leaves_color.png'}


def scale_to_mean(path: Path, target, out_path: Path) -> tuple:
    """Writes path's picture to out_path scaled, in linear light, so its opaque texels' mean is target (sRGB); the mean it reached. Again
    on the same picture changes it by no more than a rounding."""
    from PIL import Image
    from vegetation.colour import linear_to_srgb, srgb_to_linear
    rgba = np.asarray(Image.open(path).convert('RGBA'), dtype=np.float32) / 255.0
    solid = rgba[..., 3] > 0.5
    lin = srgb_to_linear(rgba[..., :3])
    want = np.asarray(target, dtype=np.float32) / 255.0
    for _ in range(4):  # the mean is taken in sRGB, the scale made in linear light: a few rounds bring them together
        mean = linear_to_srgb(lin)[solid].mean(0)
        lin = lin * (srgb_to_linear(want) / np.maximum(srgb_to_linear(mean), 1e-6))
    rgba[..., :3] = linear_to_srgb(lin)
    Image.fromarray(np.round(np.clip(rgba, 0.0, 1.0) * 255.0).astype(np.uint8), 'RGBA').save(out_path)
    return tuple(int(round(v)) for v in linear_to_srgb(lin)[solid].mean(0) * 255.0)


def place_value(value) -> tuple:
    """A GAME_LEAF_PLACES entry as (colour, markers left out, {another picture: its colour}): a colour alone, or the first two or all three."""
    if isinstance(value[0], int):
        return value, (), {}
    return (tuple(value) + ((), {}))[:3]


def place_picture(file: str, place: str) -> str:
    """A place's own copy of a plant's picture, by name."""
    return file.replace('_color.png', f'_{place}_color.png')


def place_model(model: dict, file: str, own: str, drop, also=()) -> dict:
    """A place's copy of a plant's glTF: its leaf picture own in place of file (and each (picture, its copy) of also), and the marker nodes
    named in drop left out (from the scene's list too, the nodes after them renumbered)."""
    assert not any('children' in node for node in model['nodes']), 'its nodes have children, which leaving a node out would renumber'
    for old, new in [(file, own), *also]:
        images = [image for image in model['images'] if image['uri'] == old]
        assert len(images) == 1, f'its glTF shows {old} {len(images)} times'
        images[0]['uri'] = new
    gone = [i for i, node in enumerate(model['nodes']) if node.get('name') in drop and 'mesh' not in node]
    if gone:
        renumber = {old: new for new, old in enumerate(i for i in range(len(model['nodes'])) if i not in gone)}
        model['nodes'] = [node for i, node in enumerate(model['nodes']) if i not in gone]
        for scene in model['scenes']:
            scene['nodes'] = [renumber[i] for i in scene['nodes'] if i in renumber]
    return model


def match_game_colours(out: Path, names) -> None:
    """Scales each named plant's leaf picture to its colour (leaf_target), then writes its places' copies (GAME_LEAF_PLACES)."""
    for name in names:
        if name not in LEAF_MEAN and name not in GAME_LEAF_FILE:
            continue
        folder = out / 'vegetation' / name
        if name in LEAF_MEAN:
            file, target = LEAF_MEAN[name][0], leaf_target(name)
            print(name, 'leaves', scale_to_mean(folder / file, target, folder / file), 'aimed at', tuple(round(c, 1) for c in target))
        else:
            file = GAME_LEAF_FILE[name]
        if name in LIMB_BARK_OF:
            target = GAME_PROP_MEAN[LIMB_BARK_OF[name]][1]
            print(name, 'limbs', scale_to_mean(folder / 'crown_bark_color.png', target, folder / 'crown_bark_color.png'), 'the trunk\'s', target)
        for place, value in GAME_LEAF_PLACES.get(name, {}).items():
            colour, drop, others = place_value(value)
            own = place_picture(file, place)
            print(name, place, 'leaves', scale_to_mean(folder / file, colour, folder / own), 'the game\'s', colour)
            for other, other_colour in others.items():
                print(name, place, other, scale_to_mean(folder / other, other_colour, folder / place_picture(other, place)), 'aimed at', other_colour)
            also = [(other, place_picture(other, place)) for other in others]
            model = place_model(json.loads((folder / 'crown.gltf').read_text()), file, own, drop, also)
            (folder / f'crown_{place}.gltf').write_text(json.dumps(model, indent=1))
    for name in names:
        if name in GAME_PROP_MEAN:
            file, target = GAME_PROP_MEAN[name]
            folder = out / 'props' / name
            print(name, 'colour', scale_to_mean(folder / file, target, folder / file), 'the game\'s', target)
            for other, other_target in GAME_PROP_OTHERS.get(name, []):
                print(name, other, scale_to_mean(folder / other, other_target, folder / other), 'the game\'s', other_target)




# Wise Owl Forest's pictures painted anew (vegetation/forest.py), each replacing the game's picture and its surface maps at four times its
# detail, at its paths in the data: the first of each list written, the rest (the same picture's copies in the forest's other areas, its
# sub-maps and the title's demo) given in the pack's copies.json (docs/PC.md, "Game data"). Each region's mean colour matched to the game's
# there (measured from the disc's pictures and kept as numbers), sRGB.
FOREST_PICTURES = {
    # The game's d02b01 (d02m01's picture 5), its copies in the forest's other areas, its sub-maps and the title's demo.
    'd02b01': {
        'paint': lambda seed: paint_forest_bark(seed, ForestBark(mosses=(Moss('band', 0.12, 0.48, peak=0.22, density=0.6),))),
        'seed': 81, 'regions': [((0.0, 0.0, 1.0, 1.0), (52, 45, 24))], 'spread': FOREST_BARK_SPREAD, 'spread_rows': (0.66, 1.0),
        'colour': [
            'textures/dun/mpd_pack/d02m01_img-efb6252437819f79_5.png',
            'textures/dun/mpd_pack/d02i01_img-b6c89b01041a4096_5.png',
            'textures/dun/mpd_pack/d02m01_img-678d9355db0e736e_5.png',
            'textures/gedit/s44/d02i01_img-d8d6690a5a2ac2f4_5.png',
            'textures/gedit/s84/d02m01_img-5095e9717da8dbf4_5.png',
            'textures/gedit/s97/s9701_img-f4a7a41cbdd1e92a_5.png',
            'textures/rmdat/d02i01_img-b1925b992de114ac_5.png',
        ],
        'normal': [
            'textures/dun/mpd_pack/d02i01_img-b6c89b01041a4096_5_n.png',
            'textures/gedit/s44/d02i01_img-d8d6690a5a2ac2f4_5_n.png',
            'textures/gedit/s84/d02m01_img-5095e9717da8dbf4_5_n.png',
            'textures/gedit/s97/s9701_img-f4a7a41cbdd1e92a_5_n.png',
        ],
        'occlusion': [
            'textures/dun/mpd_pack/d02i01_img-b6c89b01041a4096_5_o.png',
            'textures/gedit/s44/d02i01_img-d8d6690a5a2ac2f4_5_o.png',
            'textures/gedit/s84/d02m01_img-5095e9717da8dbf4_5_o.png',
            'textures/gedit/s97/s9701_img-f4a7a41cbdd1e92a_5_o.png',
        ],
    },
    # The game's d02b02 (d02m01's picture 1), its copies in the forest's other areas, its sub-maps and the title's demo.
    'd02b02': {
        'paint': lambda seed: paint_forest_bark(seed, ForestBark(mosses=(Moss('band', 0.04, 0.48, peak=0.25, density=0.8),))),
        'seed': 83, 'regions': [((0.0, 0.0, 1.0, 1.0), (51, 46, 23))], 'spread': FOREST_BARK_SPREAD, 'spread_rows': (0.66, 1.0),
        'colour': [
            'textures/dun/mpd_pack/d02m01_img-efb6252437819f79_1.png',
            'textures/dun/mpd_pack/d02b01_img-742cadcf4bb73150_0.png',
            'textures/dun/mpd_pack/d02i01_img-b6c89b01041a4096_1.png',
            'textures/dun/mpd_pack/d02m01_img-678d9355db0e736e_1.png',
            'textures/gedit/s44/d02i01_img-d8d6690a5a2ac2f4_1.png',
            'textures/gedit/s46/d02b01_img-912e233c1f6d92e7_0.png',
            'textures/gedit/s84/d02m01_img-5095e9717da8dbf4_1.png',
            'textures/gedit/s97/s9701_img-f4a7a41cbdd1e92a_1.png',
            'textures/rmdat/d02b01_img-f106e785a3d30e6f_0.png',
            'textures/rmdat/d02i01_img-b1925b992de114ac_1.png',
        ],
        'normal': [
            'textures/dun/mpd_pack/d02b01_img-742cadcf4bb73150_0_n.png',
            'textures/gedit/s44/d02i01_img-d8d6690a5a2ac2f4_1_n.png',
            'textures/gedit/s46/d02b01_img-912e233c1f6d92e7_0_n.png',
            'textures/gedit/s84/d02m01_img-5095e9717da8dbf4_1_n.png',
            'textures/gedit/s97/s9701_img-f4a7a41cbdd1e92a_1_n.png',
        ],
        'occlusion': [
            'textures/dun/mpd_pack/d02b01_img-742cadcf4bb73150_0_o.png',
            'textures/gedit/s44/d02i01_img-d8d6690a5a2ac2f4_1_o.png',
            'textures/gedit/s46/d02b01_img-912e233c1f6d92e7_0_o.png',
            'textures/gedit/s84/d02m01_img-5095e9717da8dbf4_1_o.png',
            'textures/gedit/s97/s9701_img-f4a7a41cbdd1e92a_1_o.png',
        ],
    },
    # The game's d02b09 (d02m01's picture 8), its copies in the forest's other areas, its sub-maps and the title's demo.
    'd02b09': {
        'paint': lambda seed: paint_forest_atlas(seed, ForestAtlas()),
        'seed': 85,
        'regions': [((0.0, 0.0, 0.5, 0.25), (35, 31, 21)), ((0.0, 0.25, 0.25, 0.5), (63, 53, 35)), ((0.25, 0.25, 0.5, 0.5), (45, 36, 25)),
                    ((0.0, 0.5, 0.5, 1.0), (52, 47, 22)), ((0.5, 0.0, 1.0, 1.0), (45, 39, 21))],
        'colour': [
            'textures/dun/mpd_pack/d02m01_img-efb6252437819f79_8.png',
            'textures/dun/mpd_pack/d02i01_img-b6c89b01041a4096_8.png',
            'textures/dun/mpd_pack/d02m01_img-678d9355db0e736e_8.png',
            'textures/gedit/s44/d02i01_img-d8d6690a5a2ac2f4_8.png',
            'textures/gedit/s84/d02m01_img-5095e9717da8dbf4_8.png',
            'textures/gedit/s97/s9701_img-f4a7a41cbdd1e92a_8.png',
            'textures/rmdat/d02i01_img-b1925b992de114ac_8.png',
        ],
        'normal': [
            'textures/dun/mpd_pack/d02b01_img-742cadcf4bb73150_13_n.png',
            'textures/gedit/s44/d02i01_img-d8d6690a5a2ac2f4_8_n.png',
            'textures/gedit/s84/d02m01_img-5095e9717da8dbf4_8_n.png',
            'textures/gedit/s97/s9701_img-f4a7a41cbdd1e92a_8_n.png',
        ],
        'occlusion': [
            'textures/dun/mpd_pack/d02b01_img-742cadcf4bb73150_13_o.png',
            'textures/gedit/s44/d02i01_img-d8d6690a5a2ac2f4_8_o.png',
            'textures/gedit/s84/d02m01_img-5095e9717da8dbf4_8_o.png',
            'textures/gedit/s97/s9701_img-f4a7a41cbdd1e92a_8_o.png',
        ],
    },
}


def match_spread(region: np.ndarray, spread, rows=(0.0, 1.0)) -> None:
    """Brings a region's brightness (sRGB, 0 to 1) to the percentiles spread (_SPREAD_AT, of 255), each texel's colour scaled with it,
    its own percentiles taken from its rows (a share of its height, its bark below its moss, as the game's were)."""
    light = region.mean(-1)
    h = light.shape[0]
    have = np.maximum.accumulate(np.percentile(light[int(rows[0] * h):int(rows[1] * h)], _SPREAD_AT) + np.arange(len(_SPREAD_AT)) * 1e-6)
    want = np.asarray(spread, np.float32) / 255.0
    lifted = np.interp(light, have, want, left=None, right=None)
    # Past its ends, the end's slope carried on.
    low_slope = (want[1] - want[0]) / max(have[1] - have[0], 1e-6)
    high_slope = (want[-1] - want[-2]) / max(have[-1] - have[-2], 1e-6)
    lifted = np.where(light < have[0], want[0] + (light - have[0]) * low_slope, lifted)
    lifted = np.where(light > have[-1], want[-1] + (light - have[-1]) * high_slope, lifted)
    region[...] = np.clip(region * (np.clip(lifted, 0, 1) / np.maximum(light, 1e-4))[..., None], 0, 1)


def match_regions(picture, regions, spread=None, spread_rows=(0.0, 1.0)) -> list:
    """Scales each region (u0, v0, u1, v1) of a picture's colour, in linear light, so its mean is its target (sRGB), its brightness first
    brought to spread where given; the means reached."""
    colour = picture.color[..., :3]
    h, w = colour.shape[:2]
    reached = []
    for (u0, v0, u1, v1), target in regions:
        region = colour[int(v0 * h):int(v1 * h), int(u0 * w):int(u1 * w)]
        if spread is not None:
            match_spread(region, spread, spread_rows)
        lin = srgb_to_linear(region)
        want = np.asarray(target, np.float32) / 255.0
        for _ in range(4):
            mean = linear_to_srgb(np.clip(lin, 0, 1)).reshape(-1, 3).mean(0)
            lin = lin * (srgb_to_linear(want) / np.maximum(srgb_to_linear(mean), 1e-6))
        region[...] = linear_to_srgb(np.clip(lin, 0, 1))
        reached.append(tuple(int(round(v)) for v in region.reshape(-1, 3).mean(0) * 255))
    return reached


def make_forest_picture(name: str, kind: dict, out: Path) -> list:
    """A forest picture (FOREST_PICTURES): its colour, normal map (green down the picture, as the data's maps) and occlusion (in red) at
    the first of its paths; the means its regions reached."""
    from PIL import Image
    picture = kind['paint'](kind['seed'])
    reached = match_regions(picture, kind['regions'], kind.get('spread'), kind.get('spread_rows', (0.0, 1.0)))
    normal = picture.normal.copy()
    normal[..., 1] = 1.0 - normal[..., 1]
    occlusion = np.repeat(picture.orm[..., :1], 3, -1)
    for array, key in ((picture.color[..., :3], 'colour'), (normal[..., :3], 'normal'), (occlusion, 'occlusion')):
        path = out / kind[key][0]
        path.parent.mkdir(parents=True, exist_ok=True)
        rgba = np.concatenate([array, np.ones(array.shape[:2] + (1,), np.float32)], -1)
        Image.fromarray((np.clip(rgba, 0, 1) * 255 + 0.5).astype(np.uint8), 'RGBA').save(path, optimize=True)
    return reached


def write_copies(out: Path) -> None:
    """The pack's copies.json: each forest picture's file (the first of its paths) and the other paths it also stands for."""
    copies = {kind[key][0]: kind[key][1:] for kind in FOREST_PICTURES.values() for key in ('colour', 'normal', 'occlusion') if len(kind[key]) > 1}
    (out / 'copies.json').write_text(json.dumps({'schema_version': 1, 'kind': 'copies', 'copies': copies}, indent=2) + '\n')


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, default=PACK, help='the pack folder to write into')
    parser.add_argument('--gallery', type=Path, help='a folder for preview pictures of each plant')
    parser.add_argument('--only', help='only these kinds, by name, comma between (to remake a few without the rest)')
    parser.add_argument('--match-colours', action='store_true', help='only match the leaf pictures already written to the game\'s colours')
    args = parser.parse_args()
    wanted = set(args.only.split(',')) if args.only else None
    if args.match_colours:
        match_game_colours(args.out, [name for name in dict.fromkeys([*LEAF_MEAN, *GAME_LEAF_FILE, *GAME_PROP_MEAN]) if wanted is None or name in wanted])
        return 0
    chosen = lambda name: wanted is None or name in wanted  # noqa: E731
    for name, kind in PALMS.items():
        if chosen(name):
            print(name, make_palm(name, kind, args.out))
    for name, kind in ROSETTES.items():
        if chosen(name):
            print(name, make_rosette(name, kind, args.out))
    for name, kind in STRANDS.items():
        if chosen(name):
            print(name, make_strand(name, kind, args.out))
    for name, kind in CANOPIES.items():
        if chosen(name):
            print(name, make_canopy(name, kind, args.out))
    for name, kind in PROPS.items():
        if chosen(name):
            print(name, make_prop(name, kind, args.out))
    for name, kind in FOREST_PICTURES.items():
        if chosen(name):
            print(name, 'regions', make_forest_picture(name, kind, args.out))
    if any(chosen(name) for name in FOREST_PICTURES):
        write_copies(args.out)
    for name, kind in KINDS.items():
        if not chosen(name):
            continue
        notes = make(name, kind, args.out)
        print(name, json.dumps({level: {k: v for k, v in note.items() if 'triangles' in k} for level, note in notes.items()}), len(notes['lod0']['lobes']), 'lobes')
        if args.gallery:
            from vegetation.preview import render
            from PIL import Image
            args.gallery.mkdir(parents=True, exist_ok=True)
            leaves = leaf_clusters(kind['seeds']['leaves'], kind['leaves'], size=512)
            wood = paint_wood(kind['seeds']['bark'], kind['bark'], 256)
            leaf_mesh, limb_mesh, _ = crown(kind['seeds']['crown'], kind['crown'], leaves.notes['rects'], 0)
            parts = [(leaf_mesh.arrays(), leaves.color, leaves.normal, True), (limb_mesh.arrays(), wood.color, None, False)]
            Image.fromarray(render(parts, [0, 1.2, 4.6], [0, 1.0, 0])).save(args.gallery / f'{name}.png')
    match_game_colours(args.out, [name for name in dict.fromkeys([*LEAF_MEAN, *GAME_LEAF_FILE, *GAME_PROP_MEAN]) if chosen(name)])
    return 0


if __name__ == '__main__':
    sys.exit(main())
