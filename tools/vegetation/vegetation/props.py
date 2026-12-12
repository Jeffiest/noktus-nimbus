"""Hard-surface props for the High Detail Meshes pack (docs/HIGH_DETAIL_MESHES.md): built at their budget from parameters and seeds, painted
in the game's colours as its own pictures are (paint.painterly), each a glTF the vegetation rules lay where the game's cards or pieces were."""

from __future__ import annotations

import math
from dataclasses import dataclass

import numpy as np

from .colour import linear_to_srgb, srgb_to_linear
from .mesh import Mesh
from .paint import Picture, _value_noise, normal_from_height, painterly


def _unit(v: np.ndarray) -> np.ndarray:
    length = float(np.linalg.norm(v))
    return v / length if length > 1e-9 else v


@dataclass
class Chain:
    """An iron chain along its card (an each_card model: y 0 to 1 from the card's low v's end to its high v's, scaled by its length), its
    links interlocking, each a quarter turn from the last, as the game's picture of one draws them face on and edge on by turns."""
    links: int = 34                 # the game's picture: 17 face on and 17 edge on down its strip
    width: float = 0.057            # a link's outer width, of the chain's length (the picture's links are about as wide as long)
    wire: float = 0.0075            # its wire's radius
    straight: float = 0.002         # half the straight part of its long sides (0: round)
    overlap: float = 1.05           # its inner length against the pitch, so each holds the next
    around: int = 8                 # points round a link
    sides: int = 3                  # round its wire
    tiles: int = 2                  # the iron picture's repeats round a link


def chain(seed: int, kind: Chain) -> tuple[Mesh, dict]:
    """The chain's links, each a closed tube round a stadium: its normals the wire's own (smooth), its occlusion darker where the next link
    passes through it (its ends), its uv across the wire and round the link."""
    rng = np.random.default_rng(seed)
    mesh = Mesh()
    pitch = 1.0 / kind.links
    # Its ends' semicircles' radius, from its width; the straight part between them, from the pitch it must hold.
    bend = kind.width / 2.0 - kind.wire
    straight = max(kind.straight, pitch * kind.overlap / 2.0 - bend + kind.wire)
    for link in range(kind.links):
        centre = np.array([0.0, (link + 0.5) * pitch, 0.0])
        # Face on and edge on by turns, with a little play (a real chain's links don't lie square).
        turn = (0.0 if link % 2 == 0 else 0.5 * math.pi) + rng.normal(0.0, 0.06)
        across = np.array([math.cos(turn), 0.0, math.sin(turn)])
        up = _unit(np.array([0.0, 1.0, 0.0]) + rng.normal(0.0, 0.03) * np.cross(across, [0.0, 1.0, 0.0]))
        normal_axis = _unit(np.cross(across, up))
        rows = []
        for k in range(kind.around + 1):
            # Round a stadium: its long sides along y, its ends' semicircles; the last point the first again, its uv at the picture's end.
            t = 2.0 * math.pi * (k % kind.around + 0.5) / kind.around
            c, s_ = math.cos(t), math.sin(t)
            side = math.copysign(1.0, c)
            point = centre + bend * s_ * across + (straight * side + bend * c) * up
            # Out from the stadium's own middle line, in its plane.
            outward = _unit(s_ * across + c * up)
            # Where the next link passes through (its ends), a little darker.
            occlusion = 1.0 - 0.35 * c * c
            row = []
            for s in range(kind.sides + 1):
                a = 2.0 * math.pi * s / kind.sides
                direction = math.cos(a) * outward + math.sin(a) * normal_axis
                row.append(mesh.add(point + kind.wire * direction, direction, (s / kind.sides, kind.tiles * k / kind.around), occlusion=occlusion))
            rows.append(row)
        for k in range(kind.around):
            a, b = rows[k], rows[k + 1]
            for s in range(kind.sides):
                mesh.triangle(a[s], b[s + 1], b[s])
                mesh.triangle(a[s], a[s + 1], b[s + 1])
    return mesh, {'triangles': mesh.triangles, 'links': kind.links}


@dataclass
class Iron:
    """Wrought iron as Dark Cloud paints it: a dull grey, darker in its pits, rust in patches."""
    base: tuple[int, int, int] = (86, 84, 77)
    rust: tuple[int, int, int] = (104, 66, 40)
    rust_share: float = 0.18
    roughness: float = 0.55


def paint_iron(seed: int, kind: Iron, size: int = 256) -> Picture:
    """Iron, tiling both ways: pitted, scratched round its wire (lines of v), rusted in patches; its roughness higher where it's rusted."""
    rng = np.random.default_rng(seed)
    coarse = _value_noise(rng, size, 4)
    mid = _value_noise(rng, size, 16)
    fine = _value_noise(rng, size, 64)
    pits = np.clip((fine - 0.72) * 5.0, 0.0, 1.0)
    ys, xs = np.mgrid[0:size, 0:size].astype(np.float32) / size
    scratches = np.clip(1.0 - np.abs(((ys * 40.0 + 0.3 * mid) % 1.0) - 0.5) * 20.0, 0.0, 1.0) * (mid > 0.6)
    height = 0.6 * mid + 0.3 * fine - 0.8 * pits - 0.15 * scratches
    rusty = np.clip((coarse - (1.0 - kind.rust_share)) * 4.0 + 0.6 * pits, 0.0, 1.0)
    base = srgb_to_linear(np.array(kind.base) / 255.0)
    rust = srgb_to_linear(np.array(kind.rust) / 255.0)
    colour = base * (0.75 + 0.5 * mid)[..., None] * (1.0 - 0.45 * pits)[..., None]
    colour = colour + (rust - colour) * rusty[..., None] * 0.8
    colour = painterly(colour, seed, 0.6, tiling=True)
    alpha = np.ones((size, size), np.float32)
    # Softened by a texel, wrapping, so the picture still tiles.
    softened = sum(np.roll(np.roll(height, dy, 0), dx, 1) for dy in (-1, 0, 1) for dx in (-1, 0, 1)) / 9.0
    normal = normal_from_height(softened, alpha, strength=size / 64.0)
    occlusion = np.clip(1.0 - 0.5 * pits, 0.0, 1.0)
    roughness = np.clip(kind.roughness + 0.3 * rusty - 0.1 * scratches, 0.0, 1.0)
    color_out = np.concatenate([linear_to_srgb(np.clip(colour, 0.0, 1.0)), alpha[..., None]], -1)
    normal_out = np.concatenate([normal * 0.5 + 0.5, alpha[..., None]], -1)
    orm = np.stack([occlusion, roughness, np.zeros_like(alpha), alpha], -1)
    return Picture(color_out, normal_out, orm)
