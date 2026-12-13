"""The High Detail Meshes pack's models checked in Blender (docs/HIGH_DETAIL_MESHES.md, stage 5: its bmesh validation), headless:

  blender --background --factory-startup --python tools/vegetation/blender_qa.py -- [pack folder]

Each model's glTF is imported as Blender reads it, and each of its meshes checked with bmesh: no loose vertices, no faces of no area, no
face twice; for a closed prop (CLOSED: a chain's links, a log with its cut ends), its vertices merged where glTF splits them at a seam,
no edge that isn't shared by exactly two faces and every face facing outwards (as Blender's recalculated normals face). Cards, strips and
open tubes (leaves, vines, ropes, a lashing) are open by design: only the first three. Prints a line a model; exits 1 on a failure."""

import sys
from pathlib import Path

import bmesh
import bpy

# Props whose nearest level is closed: every part a closed surface once its seams are merged.
CLOSED = {'chain': ['lod0'], 'fence_log': ['lod0'], 'rail_fence': ['lod0']}


def check_mesh(name, obj, closed):
    failures = []
    mesh = obj.data
    bm = bmesh.new()
    bm.from_mesh(mesh)
    loose = [v for v in bm.verts if not v.link_faces]
    degenerate = [f for f in bm.faces if f.calc_area() < 1e-12]
    seen, twice = set(), 0
    for face in bm.faces:
        key = tuple(sorted(v.index for v in face.verts))
        twice += key in seen
        seen.add(key)
    if loose:
        failures.append(f'{name}/{obj.name}: {len(loose)} loose vertices')
    if degenerate:
        failures.append(f'{name}/{obj.name}: {len(degenerate)} faces of no area')
    if twice:
        failures.append(f'{name}/{obj.name}: {twice} faces twice')
    note = f'{len(bm.faces)} faces'
    if closed:
        # glTF splits a vertex where its uvs or normals differ (a seam); Blender's welding by distance joins them again.
        bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-5)
        open_edges = [e for e in bm.edges if len(e.link_faces) != 2]
        if open_edges:
            failures.append(f'{name}/{obj.name}: {len(open_edges)} edges not shared by two faces')
        facing = [f.normal.copy() for f in bm.faces]
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        flipped = sum(1 for f, n in zip(bm.faces, facing) if f.normal.dot(n) < 0)
        if flipped:
            failures.append(f'{name}/{obj.name}: {flipped} faces facing in')
        note += f', closed ({len(open_edges)} open edges, {flipped} facing in)'
    bm.free()
    return failures, note


def main():
    argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    pack = Path(argv[0]) if argv else Path(__file__).resolve().parents[2] / 'port' / 'datapacks' / 'high_detail_meshes'
    failures = []
    files = sorted(pack.glob('vegetation/*/crown*.gltf')) + sorted(pack.glob('props/*/model.gltf'))
    for file in files:
        # A place's copy is its plant's glTF but for a picture: checked once, with its plant.
        if file.stem != 'crown' and file.stem != 'model':
            continue
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.gltf(filepath=str(file))
        name = file.parent.name
        notes = []
        for obj in bpy.context.scene.objects:
            if obj.type != 'MESH':
                continue
            node = obj.name.split('.')[0]
            found, note = check_mesh(name, obj, node in CLOSED.get(name, []))
            failures += found
            notes.append(f'{node} {note}')
        print(f'{name}: ' + '; '.join(notes))
    print('\n'.join(['', 'failures:'] + failures) if failures else '\nall pass')
    sys.exit(1 if failures else 0)


main()
