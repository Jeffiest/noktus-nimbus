"""Triangle meshes as the generators build them: positions, normals, uvs, a second uv set (the wind's weights: x how far the place sways
with its branch, y how much it flutters), per-vertex occlusion (glTF's `_OCCLUSION`, as export-model writes it: how much of the sky's light
reaches it, 1 all), a colour each (glTF's `COLOR_0`, 0 to 1, times the picture: 1 as painted; the game multiplies it in its colour encoding, as export-model
writes a model's colours, so 0.7 darkens the light to about 0.46) and 32-bit indices, in metres, +y up (glTF's)."""

from __future__ import annotations

from dataclasses import dataclass, field

import numpy as np


@dataclass
class Mesh:
    positions: list = field(default_factory=list)
    normals: list = field(default_factory=list)
    uvs: list = field(default_factory=list)
    wind: list = field(default_factory=list)
    occlusion: list = field(default_factory=list)
    colours: list = field(default_factory=list)
    indices: list = field(default_factory=list)

    def add(self, position, normal, uv, wind=(0.0, 0.0), occlusion=1.0, colour=(1.0, 1.0, 1.0)) -> int:
        self.positions.append(np.asarray(position, np.float32))
        self.normals.append(np.asarray(normal, np.float32))
        self.uvs.append(np.asarray(uv, np.float32))
        self.wind.append(np.asarray(wind, np.float32))
        self.occlusion.append(float(occlusion))
        self.colours.append(np.asarray(colour, np.float32))
        return len(self.positions) - 1

    def triangle(self, a: int, b: int, c: int) -> None:
        self.indices.extend((a, b, c))

    @property
    def triangles(self) -> int:
        """As written: those of no area left out (arrays)."""
        return len(self.arrays()['indices']) // 3

    def arrays(self) -> dict[str, np.ndarray]:
        positions = np.array(self.positions, np.float32).reshape(-1, 3)
        # No triangle of no area (a frond's tip where its edges meet): nothing to draw, but a triangle all the same.
        triangles = np.array(self.indices, np.uint32).reshape(-1, 3)
        if len(triangles):
            a, b, c = positions[triangles[:, 0]], positions[triangles[:, 1]], positions[triangles[:, 2]]
            triangles = triangles[np.linalg.norm(np.cross(b - a, c - a), axis=1) > 1e-10]
        return {
            'POSITION': positions,
            'NORMAL': np.array(self.normals, np.float32).reshape(-1, 3),
            'TEXCOORD_0': np.array(self.uvs, np.float32).reshape(-1, 2),
            'TEXCOORD_1': np.array(self.wind, np.float32).reshape(-1, 2),
            '_OCCLUSION': np.array(self.occlusion, np.float32).reshape(-1, 1),
            'COLOR_0': np.array(self.colours, np.float32).reshape(-1, 3),
            'indices': triangles.reshape(-1),
        }
