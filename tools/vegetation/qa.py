#!/usr/bin/env python3
"""The High Detail Meshes pack's models checked against docs/HIGH_DETAIL_MESHES.md (stage 5): each level's triangles against its role's
budget, degenerate triangles, the materials (metallicFactor 0, cut-outs MASK at 0.5, foliage marked), and the leaf pictures' mean colour
against its target (generate.leaf_target: the game's card's, GAME_LEAF_MEAN, or our own, OWN_LEAF_MEAN, in the owner's shade). Prints a
report; exits 1 if anything fails.
  python3 tools/vegetation/qa.py [pack folder]"""

from __future__ import annotations

import json
import struct
import sys
from pathlib import Path

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
PACK = HERE.parents[1] / 'port' / 'datapacks' / 'high_detail_meshes'

# Each model's role (docs/HIGH_DETAIL_MESHES.md, section 2): lod0's ceiling. A strand's (each_card) is per card; lod1 at most half lod0.
ROLES = {
    'broadleaf': ('Medium Environment Asset', 3000), 'palm': ('Medium Environment Asset', 3000),
    'shrub': ('Medium Environment Asset', 3000), 'hedge': ('Medium Environment Asset', 3000),
    'forest_bush': ('Medium Environment Asset', 3000), 'billboard_tree': ('Medium Environment Asset', 3000),
    'matataki_tree': ('Medium Environment Asset', 3000),
    'agave': ('Small / Background Prop', 1000), 'fern': ('Small / Background Prop', 1000), 'broad_leaf': ('Small / Background Prop', 1000),
    'grass_tuft': ('Small / Background Prop', 1000),  # a clump of blades, not one cluster
    'ivy': ('Foliage cluster, a card', 400), 'leafy_vine': ('Foliage cluster, a card', 400), 'moss_strand': ('Foliage cluster, a card', 400),
    'twisted_vine': ('Foliage cluster, a card', 400), 'ivy_curtain': ('Foliage cluster, a card', 400), 'canopy': ('Small / Background Prop, a card', 1000),  # each card a rounded mass of 260 cluster cards
    # Over the repeated props' 600: the castle's chains have 34 links down each card, as the game's picture draws them (the look first);
    # 36 cards in all, only in the castle.
    'chain': ('Modular / Repeated Prop, the look first', 1700),
    'fence_log': ('Modular / Repeated Prop, one pole of a fence section', 200),  # a section of two rails and a post under 400
    'rail_fence': ('Modular / Repeated Prop, one pole of a fence section', 200),  # a card's two rails and two posts, 336 with lashings
    'rope_rail': ('Modular / Repeated Prop, one length of a rope', 50),  # eight lengths a card, 96
    'rope_strand': ('Modular / Repeated Prop, one length of a rope', 50),  # one length a strip
    'trunk': ('Material carrier, never drawn', 50),  # a trunk rule's tubes are built at run time, 24 triangles a ring
    'trunk_matataki': ('Material carrier, never drawn', 50),
    'forest_trunk': ('Material carrier, never drawn', 50),  # a bark rule's trunks are the map's own made finer at run time
    'forest_branch': ('Material carrier, never drawn', 50),
    'rock': ('Material carrier, never drawn', 50),  # a rock rule's rocks are the game's made finer at run time, sixteen triangles a triangle
    'sign_moss': ('Material carrier, never drawn', 50),  # an overgrown rule's shell is built over the sign at run time
    'moss_mat': ('Material carrier, never drawn', 50),
    'lichen_fringe': ('Material carrier, never drawn', 50),  # a fringe rule's lichen is laid over the game's cards at run time  # a mat rule's moss is laid over the game's cards at run time
    'palm_trunk_coconut': ('Material carrier, never drawn', 50),
    'palm_trunk_date': ('Material carrier, never drawn', 50),
}

COMPONENT = {5120: 'b', 5121: 'B', 5122: 'h', 5123: 'H', 5125: 'I', 5126: 'f'}
WIDTH = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}


def read(gltf: dict, blob: bytes, accessor: int) -> np.ndarray:
    a = gltf['accessors'][accessor]
    view = gltf['bufferViews'][a['bufferView']]
    kind = COMPONENT[a['componentType']]
    count, width = a['count'], WIDTH[a['type']]
    start = view.get('byteOffset', 0) + a.get('byteOffset', 0)
    data = struct.unpack_from(f'<{count * width}{kind}', blob, start)
    return np.asarray(data).reshape(count, width) if width > 1 else np.asarray(data)


def check(folder: Path, game_means: dict, game_places: dict, file: str = 'crown.gltf', target_of=None) -> list[str]:
    name = folder.name
    gltf = json.loads((folder / file).read_text())
    blob = (folder / gltf['buffers'][0]['uri']).read_bytes()
    failures = []
    counts = {}
    degenerate = 0
    for node in gltf['nodes']:
        if 'mesh' not in node:
            continue
        tris = 0
        for prim in gltf['meshes'][node['mesh']]['primitives']:
            index = read(gltf, blob, prim['indices']).reshape(-1, 3)
            pos = read(gltf, blob, prim['attributes']['POSITION'])
            tris += len(index)
            a, b, c = pos[index[:, 0]], pos[index[:, 1]], pos[index[:, 2]]
            area = np.linalg.norm(np.cross(b - a, c - a), axis=1)
            degenerate += int((area < 1e-10).sum())
        counts[node['name']] = counts.get(node['name'], 0) + tris
    # How well its nearest level reuses the GPU's vertex cache (vegetation/optimise.py's measure; cards that share no corners can't do
    # better than 2): reported, not checked.
    from vegetation.optimise import miss_ratio
    near = [read(gltf, blob, prim['indices']) for node in gltf['nodes'] if node.get('name') == 'lod0' and 'mesh' in node
            for prim in gltf['meshes'][node['mesh']]['primitives']]
    acmr = max((miss_ratio(i) for i in near), default=0.0)
    role, ceiling = ROLES.get(name, ('(no role)', None))
    lod0 = counts.get('lod0', 0) + counts.get('lod0_limbs', 0)
    lod1 = counts.get('lod1', 0) + counts.get('lod1_limbs', 0)
    line = f'{name}: {role}; lod0 {lod0}' + (f' / {ceiling}' if ceiling else '') + (f', lod1 {lod1}' if lod1 else '') + f'; cache misses {acmr:.2f}'
    if ceiling and lod0 > ceiling:
        failures.append(f'{name}: lod0 {lod0} over {ceiling}')
    if lod1 and lod1 > lod0 * 0.5:
        failures.append(f'{name}: lod1 {lod1} over half lod0')
    if degenerate:
        failures.append(f'{name}: {degenerate} degenerate triangles')
    for material in gltf['materials']:
        pbr = material.get('pbrMetallicRoughness', {})
        if pbr.get('metallicFactor', 1.0) != 0.0:
            failures.append(f"{name}/{material['name']}: metallicFactor {pbr.get('metallicFactor', 1.0)}")
        foliage = material.get('extras', {}).get('foliage', False)
        if foliage and (material.get('alphaMode') != 'MASK' or material.get('alphaCutoff', 0.5) != 0.5):
            failures.append(f"{name}/{material['name']}: foliage not MASK at 0.5")
    if name in game_means:
        file, target = game_means[name][0], target_of(name) if target_of is not None else game_means[name][1]
        rgba = np.asarray(Image.open(folder / file).convert('RGBA'))
        solid = rgba[..., 3] > 127
        mean = rgba[..., :3][solid].mean(0)
        off = float(np.abs(mean - np.asarray(target)).max())
        line += f'; colour {tuple(int(round(v)) for v in mean)} aimed at {tuple(round(float(v), 1) for v in target)}'
        if off > 2.0:
            failures.append(f'{name}: colour off its target by {off:.0f}')
        import generate
        for other, other_target in generate.GAME_PROP_OTHERS.get(name, []):
            rgba = np.asarray(Image.open(folder / other).convert('RGBA'))
            mean = rgba[..., :3][rgba[..., 3] > 127].mean(0)
            if float(np.abs(mean - np.asarray(other_target)).max()) > 2.0:
                failures.append(f'{name}/{other}: colour {tuple(int(round(v)) for v in mean)} off its target {other_target}')
    import generate
    if name in generate.LIMB_BARK_OF and (folder / 'crown_bark_color.png').exists():
        # A crown's limbs in its round trunks' bark, on the trunk's colour.
        target = generate.GAME_PROP_MEAN[generate.LIMB_BARK_OF[name]][1]
        rgba = np.asarray(Image.open(folder / 'crown_bark_color.png').convert('RGBA'))
        mean = rgba[..., :3][rgba[..., 3] > 127].mean(0)
        line += f'; limbs {tuple(int(round(v)) for v in mean)} aimed at {target}'
        if float(np.abs(mean - np.asarray(target)).max()) > 2.0:
            failures.append(f'{name}/crown_bark_color.png: colour {tuple(int(round(v)) for v in mean)} off its trunk\'s {target}')
    for place, value in game_places.get(name, {}).items():
        # A place's copy (generate.GAME_LEAF_PLACES): the plant's glTF but for its leaf picture and the markers it leaves out, that picture
        # on the place's colour.
        import generate
        target, drop, others = generate.place_value(value)
        file = game_means[name][0] if name in game_means else generate.GAME_LEAF_FILE[name]
        own = file.replace('_color.png', f'_{place}_color.png')
        copy = folder / f'crown_{place}.gltf'
        if not copy.exists() or not (folder / own).exists():
            failures.append(f'{name}: no {place} copy')
            continue
        expected = generate.place_model(json.loads(json.dumps(gltf)), file, own, drop,
                                        [(other, generate.place_picture(other, place)) for other in others])
        if json.loads(copy.read_text()) != expected:
            failures.append(f'{name}: crown_{place}.gltf not crown.gltf with {own}')
        rgba = np.asarray(Image.open(folder / own).convert('RGBA'))
        mean = rgba[..., :3][rgba[..., 3] > 127].mean(0)
        off = float(np.abs(mean - np.asarray(target)).max())
        line += f'; {place} {tuple(int(round(v)) for v in mean)} against {target}'
        if off > 2.0:
            failures.append(f'{name}: {place} colour off by {off:.0f}')
    print(line + ('' if degenerate == 0 else f'; {degenerate} degenerate'))
    return failures


def main() -> int:
    pack = Path(sys.argv[1]) if len(sys.argv) > 1 else PACK
    import generate
    failures = []
    for folder in sorted((pack / 'vegetation').iterdir()):
        if (folder / 'crown.gltf').exists():
            failures += check(folder, generate.LEAF_MEAN, generate.GAME_LEAF_PLACES, target_of=generate.leaf_target)
    for folder in sorted((pack / 'props').iterdir()) if (pack / 'props').exists() else []:
        if (folder / 'model.gltf').exists():
            failures += check(folder, generate.GAME_PROP_MEAN, {}, 'model.gltf')
    print('\n'.join(['', 'failures:'] + failures) if failures else '\nall pass')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
