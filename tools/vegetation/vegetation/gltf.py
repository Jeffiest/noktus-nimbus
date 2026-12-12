"""glTF 2.0 out: a .gltf, its .bin and its PNG pictures beside it, metallic-roughness materials as the format has them."""

from __future__ import annotations

import json
import struct
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np
from PIL import Image

from .optimise import optimise
from .paint import Picture


@dataclass
class Material:
    name: str
    picture: Picture
    cutout: bool
    double_sided: bool
    foliage: bool = False
    transmission: float = 0.0   # how much light passes through (KHR_materials_diffuse_transmission)


@dataclass
class Level:
    """One level of detail: its parts, each a mesh's arrays (Mesh.arrays()) and its material's index."""
    name: str
    parts: list = field(default_factory=list)


def _png(array: np.ndarray, path: Path) -> None:
    Image.fromarray((np.clip(array, 0, 1) * 255 + 0.5).astype(np.uint8), 'RGBA').save(path, optimize=True)


def write(path: Path, materials: list[Material], levels: list[Level], extras: dict | None = None,
          markers: list[tuple[str, list[float], float]] | None = None) -> None:
    """Writes path (.gltf) and, beside it, path's stem .bin and each material's pictures. Each level is a node of its own, named so; each
    marker an empty node (its name, where it stands and how large it is, as its translation and uniform scale)."""
    path = Path(path)
    stem = path.stem
    blob = bytearray()
    views, accessors, images, textures, gltf_materials, meshes, nodes = [], [], [], [], [], [], []
    extensions_used = set()

    def view(data: bytes, target: int | None) -> int:
        while len(blob) % 4:
            blob.append(0)
        views.append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': len(data), **({'target': target} if target else {})})
        blob.extend(data)
        return len(views) - 1

    def accessor(array: np.ndarray, kind: str, component: int, target: int | None, bounds: bool = False) -> int:
        entry = {'bufferView': view(array.tobytes(), target), 'componentType': component, 'count': int(array.shape[0]), 'type': kind}
        if bounds:
            entry['min'] = array.min(0).tolist()
            entry['max'] = array.max(0).tolist()
        accessors.append(entry)
        return len(accessors) - 1

    def texture(array: np.ndarray, name: str) -> int:
        file = f'{stem}_{name}.png'
        _png(array, path.parent / file)
        images.append({'uri': file})
        textures.append({'source': len(images) - 1, 'sampler': 0})
        return len(textures) - 1

    for material in materials:
        orm = texture(material.picture.orm, f'{material.name}_orm')
        entry = {
            'name': material.name,
            'pbrMetallicRoughness': {
                'baseColorTexture': {'index': texture(material.picture.color, f'{material.name}_color')},
                # Plants are never metal: the material picture's blue is a leaf's thickness, which glTF would read as metal (Noktus draws no
                # metal, but Blender and other glTF tools do).
                'metallicFactor': 0.0,
                'roughnessFactor': 1.0,
                'metallicRoughnessTexture': {'index': orm},
            },
            'normalTexture': {'index': texture(material.picture.normal, f'{material.name}_normal')},
            'occlusionTexture': {'index': orm},
            'doubleSided': material.double_sided,
        }
        if material.cutout:
            entry['alphaMode'] = 'MASK'
            entry['alphaCutoff'] = 0.5
        if material.transmission > 0.0:
            entry['extensions'] = {'KHR_materials_diffuse_transmission': {'diffuseTransmissionFactor': material.transmission}}
            extensions_used.add('KHR_materials_diffuse_transmission')
        if material.foliage:
            entry['extras'] = {'foliage': True}
        gltf_materials.append(entry)

    for level in levels:
        primitives = []
        for arrays, material in level.parts:
            # In the order the GPU draws it best (stage 5: its vertex cache, then its fetches), the same mesh.
            arrays = optimise(arrays)
            attributes = {
                'POSITION': accessor(arrays['POSITION'], 'VEC3', 5126, 34962, bounds=True),
                'NORMAL': accessor(arrays['NORMAL'], 'VEC3', 5126, 34962),
                'TEXCOORD_0': accessor(arrays['TEXCOORD_0'], 'VEC2', 5126, 34962),
                'TEXCOORD_1': accessor(arrays['TEXCOORD_1'], 'VEC2', 5126, 34962),
                '_OCCLUSION': accessor(arrays['_OCCLUSION'], 'SCALAR', 5126, 34962),
                'COLOR_0': accessor(arrays['COLOR_0'], 'VEC3', 5126, 34962),
            }
            primitives.append({'attributes': attributes, 'indices': accessor(arrays['indices'], 'SCALAR', 5125, 34963), 'material': material, 'mode': 4})
        meshes.append({'name': level.name, 'primitives': primitives})
        nodes.append({'name': level.name, 'mesh': len(meshes) - 1})
    for name, at, size in markers or []:
        nodes.append({'name': name, 'translation': [float(v) for v in at], 'scale': [size, size, size]})

    document = {
        'asset': {'version': '2.0', 'generator': 'noktus-nimbus tools/vegetation'},
        'scene': 0,
        'scenes': [{'nodes': list(range(len(nodes)))}],
        'nodes': nodes,
        'meshes': meshes,
        'materials': gltf_materials,
        'textures': textures,
        'images': images,
        'samplers': [{'magFilter': 9729, 'minFilter': 9987, 'wrapS': 10497, 'wrapT': 10497}],
        'accessors': accessors,
        'bufferViews': views,
        'buffers': [{'uri': f'{stem}.bin', 'byteLength': len(blob)}],
    }
    if extensions_used:
        document['extensionsUsed'] = sorted(extensions_used)
    if extras:
        document['extras'] = extras
    (path.parent / f'{stem}.bin').write_bytes(bytes(blob))
    path.write_text(json.dumps(document, indent=1))


__all__ = ['Material', 'Level', 'write', 'struct']
