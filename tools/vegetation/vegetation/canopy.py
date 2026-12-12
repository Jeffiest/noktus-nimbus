"""A mass of the forest's canopy, a higher-resolution version of the game's own card it stands in for: Wise Owl Forest's overhead leaves
are round cards of small leaves seen from below, tilted every way about the branch tops and the ceiling. Each becomes a rounded mass of
leaf clusters the card's size, lumpy at its rim as the card's picture is, with depth either side of the card's plane, so overlapping cards
make a canopy with body instead of flat sheets."""

from __future__ import annotations

import math
from dataclasses import dataclass

import numpy as np

from .mesh import Mesh
from .tree import _frame
from .trim import mirrored


@dataclass
class CanopyPatch:
    """In the card's unit frame (x -0.5 to 0.5 across, y 0 to 1 along, z out of its face): lobes round a middle one, flattened through z."""

    lobes: tuple[int, int] = (7, 9)                  # round the middle one
    lobe_size: tuple[float, float] = (0.15, 0.22)    # their radius, of the card's length
    middle: float = 0.27                             # the middle lobe's radius
    reach: float = 0.29                              # how far out the rim's lobes stand from the middle
    flat: float = 0.5                                # a lobe's depth through z, of its radius
    cards: int = 170                                 # leaf cards
    card_size: tuple[float, float] = (0.12, 0.18)    # a card's side, of the card's length
    lobe_normal: float = 0.6                         # how much a card's normals are its lobe's rounded shape,
    card_normal: float = 0.4                         # and its own facing
    inner: float = 0.08                              # the share of cards deep inside, darkening the gaps
    lobe_tone: tuple[float, float] = (0.75, 1.05)    # how dark and light a lobe's leaves are made


def canopy_patch(seed: int, kind: CanopyPatch, cells: list[tuple[float, float, float, float]],
                 shapes: list[list[tuple[float, float]]] | None = None) -> tuple[Mesh, dict]:
    """A canopy mass: its leaf cards (on the cluster picture's cells, each u0, v0, u1, v1, its twig's base at the middle of v1's edge) and
    notes."""
    rng = np.random.default_rng(seed)
    middle = np.array([0.0, 0.5, 0.0])
    count = int(rng.integers(kind.lobes[0], kind.lobes[1] + 1))
    lobes = [(middle, kind.middle)]
    for i in range(count):
        a = 2.0 * math.pi * (i + rng.uniform(-0.25, 0.25)) / count
        size = float(rng.uniform(*kind.lobe_size))
        out = kind.reach * rng.uniform(0.85, 1.1)
        lobes.append((middle + np.array([math.cos(a) * out, math.sin(a) * out, rng.uniform(-0.04, 0.04)]), size))
    squash = np.array([1.0, 1.0, kind.flat])
    tones = [float(rng.uniform(*kind.lobe_tone)) for _ in lobes]

    def depth(p: np.ndarray) -> float:
        """How far inside the mass's surface a place is (negative outside), its lobes flattened."""
        return max(size - float(np.linalg.norm((p - at) / squash)) for at, size in lobes)

    leaves = Mesh()
    placed = tries = 0
    weights = np.array([size * size for _, size in lobes])
    weights /= weights.sum()
    while placed < kind.cards and tries < kind.cards * 40:
        tries += 1
        lobe = int(rng.choice(len(lobes), p=weights))
        at, size = lobes[lobe]
        direction = rng.normal(size=3)
        direction /= np.linalg.norm(direction)
        inner = rng.random() < kind.inner
        point = at + direction * squash * size * (rng.uniform(0.3, 0.6) if inner else rng.uniform(0.8, 1.02))
        if depth(point) > 0.08 and not inner:
            continue                                     # buried in another lobe: never seen
        side_len = float(rng.uniform(*kind.card_size))
        # Its twig rooted inwards, its leaves reaching out of the mass (the flattened lobe's own normal there); its face turned about that
        # at random.
        out = direction / squash
        out /= np.linalg.norm(out)
        up = out * 0.75 + rng.normal(0, 0.3, 3)
        up /= np.linalg.norm(up)
        across, _ = _frame(up)
        turn = rng.uniform(0, math.pi)
        side_axis = across * math.cos(turn) + np.cross(up, across) * math.sin(turn)
        face = np.cross(side_axis, up)
        own = face if np.dot(face, out) >= 0.0 else -face
        base = point - up * side_len * 0.45
        cell = int(rng.integers(len(cells)))
        u0, v0, u1, v1 = cells[cell]
        shade = float(rng.uniform(0.75, 1.0)) * tones[lobe]
        colour = (shade, shade, shade * 0.96)
        flip = rng.random() < 0.5
        # Cut to its leaves (trim.py), mirrored with its picture.
        corners = shapes[cell] if shapes else [(-0.5, 0.0), (0.5, 0.0), (0.5, 1.0), (-0.5, 1.0)]
        corners = mirrored(corners) if flip and shapes else corners
        indices = []
        for cx, cy in corners:
            p = base + side_axis * cx * side_len + up * cy * side_len
            rounded = (p - at) / (squash * squash)       # the flattened lobe's normal, as its shape faces
            normal = rounded / max(float(np.linalg.norm(rounded)), 1e-6) * kind.lobe_normal + own * kind.card_normal
            normal /= np.linalg.norm(normal)
            u = u0 + (cx + 0.5) * (u1 - u0)
            if flip:
                u = u0 + u1 - u
            v = v1 - cy * (v1 - v0)
            # Deeper in the mass, darker; deep inside, darker still (its gaps seen through).
            radial = float(np.linalg.norm((p - middle) / (squash * (kind.reach + kind.lobe_size[1]))))
            occlusion = float(np.clip(0.15 + 0.85 * radial ** 2, 0.15, 1.0)) * (0.3 if inner else 1.0)
            indices.append(leaves.add(p, normal, (u, v), (0.0, cy), occlusion, colour))
        for k in range(1, len(indices) - 1):
            leaves.triangle(indices[0], indices[k], indices[k + 1])
        placed += 1
    # On the card's middle: the rim's lobes, at random, leave the mass off it a little.
    positions = np.array(leaves.positions)
    shift = np.array([0.0, 0.5, 0.0]) - 0.5 * (positions.min(0) + positions.max(0))
    shift[2] = 0.0
    leaves.positions = [p + shift for p in leaves.positions]
    return leaves, {'triangles': leaves.triangles, 'cards': placed}
