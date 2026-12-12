"""A mass of the forest's canopy, a higher-resolution version of the game's own card it stands in for: Wise Owl Forest's overhead leaves
are round cards of small leaves seen from below, tilted every way about the branch tops and the ceiling. Each becomes a rounded mass of
leaf clusters the card's size, lumpy at its rim as the card's picture is, with depth either side of the card's plane, so overlapping cards
make a canopy with body instead of flat sheets."""

from __future__ import annotations

import math
from dataclasses import dataclass

import numpy as np

from .mesh import Mesh
from .paint import Picture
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


def masses(clusters: Picture, seed: int, size: int = 1024, per_cell: tuple[int, int] = (10, 13), height: tuple[float, float] = (0.3, 0.38),
           behind: float = 0.78) -> Picture:
    """A picture of 2 by 2 larger leaf masses, each several of `clusters`' painted twig clusters (as they are, mirrored at random) heaped round
    the cell's foot, the further back the darker: a large card that shows as many leaves as several small ones, for a fraction of their
    overdraw. Each cluster's height a share of the cell; colour bled under the clear texels, as the painter does, for the mip levels."""
    from PIL import Image
    rng = np.random.default_rng(seed)
    step = size // 2
    src_h, src_w = clusters.color.shape[:2]
    color = np.zeros((size, size, 4), np.float32)
    normal = np.zeros((size, size, 4), np.float32)
    normal[...] = (0.5, 0.5, 1.0, 1.0)
    orm = np.zeros((size, size, 4), np.float32)
    orm[..., 0] = 1.0  # no occlusion under the clear texels, as the painter leaves them: a smaller mip level doesn't darken a leaf's edge
    orm[..., 1] = 0.55
    orm[..., 3] = 1.0

    def scaled(array: np.ndarray, box, shape) -> np.ndarray:
        x0, y0, x1, y1 = box
        out = []
        for c in range(4):
            channel = Image.fromarray(np.ascontiguousarray(array[y0:y1, x0:x1, c]).astype(np.float32), 'F')
            out.append(np.asarray(channel.resize(shape, Image.BILINEAR)))
        return np.stack(out, -1)

    boxes = [(int(u0 * src_w), int(v0 * src_h), int(np.ceil(u1 * src_w)), int(np.ceil(v1 * src_h))) for u0, v0, u1, v1 in clusters.notes['rects']]
    rects = []
    for row in range(2):
        for col in range(2):
            count = int(rng.integers(per_cell[0], per_cell[1] + 1))
            # Back to front: the first drawn lie behind, darker.
            for k in range(count):
                box = boxes[int(rng.integers(len(boxes)))]
                w, h = box[2] - box[0], box[3] - box[1]
                tall = int(step * rng.uniform(*height))
                wide = max(int(tall * w / h), 1)
                x = int(col * step + step / 2 - wide / 2 + rng.normal(0.0, step * 0.17))
                y = int(row * step + step - tall - rng.uniform(0.0, step * 0.4))
                x = int(np.clip(x, col * step, (col + 1) * step - wide))
                y = int(np.clip(y, row * step, (row + 1) * step - tall))
                c = scaled(clusters.color, box, (wide, tall))
                n = scaled(clusters.normal, box, (wide, tall))
                o = scaled(clusters.orm, box, (wide, tall))
                if rng.random() < 0.5:
                    c, n, o = c[:, ::-1], n[:, ::-1].copy(), o[:, ::-1]
                    n[..., 0] = 1.0 - n[..., 0]
                shade = behind + (1.0 - behind) * k / max(count - 1, 1)
                a = np.clip(c[..., 3:4], 0.0, 1.0)
                area = (slice(y, y + tall), slice(x, x + wide))
                # Over, in straight alpha: the colour divided back out of what covers it, so a leaf's soft edge keeps its colour.
                under = color[area][..., 3:4]
                covered = a + under * (1.0 - a)
                color[area][..., :3] = (c[..., :3] * shade * a + color[area][..., :3] * under * (1.0 - a)) / np.maximum(covered, 1e-6)
                color[area][..., 3:4] = covered
                solid = a[..., 0] >= 0.5
                normal[area][solid] = n[solid]
                o = o.copy()
                o[..., 0] *= shade
                orm[area][solid] = o[solid]
            cell = color[row * step:(row + 1) * step, col * step:(col + 1) * step, 3]
            ys, xs = np.nonzero(cell > 0.02)
            reach = max(step / 2 - xs.min(), xs.max() + 1 - step / 2) + 2
            top = max(ys.min() - 2, 0)
            rects.append(((col * step + step / 2 - reach) / size, (row * step + top) / size,
                          (col * step + step / 2 + reach) / size, (row + 1) * step / size))
    # Colour under the clear texels from the leaves round them, so a smaller mip level keeps the leaves' colour at their edge.
    alpha = color[..., 3:4]
    rgb = color[..., :3] * (alpha >= 0.5)
    weight = (alpha >= 0.5).astype(np.float32)
    def around(array: np.ndarray) -> np.ndarray:
        # Each texel's eight neighbours and itself, the picture's edge repeated rather than wrapped to the far side.
        padded = np.pad(array, ((1, 1), (1, 1), (0, 0)), mode='edge')
        return sum(padded[1 + dy:1 + dy + size, 1 + dx:1 + dx + size] for dy in (-1, 0, 1) for dx in (-1, 0, 1))

    for _ in range(16):
        grown = around(rgb)
        count = around(weight)
        fill = (weight == 0.0) & (count > 0.0)
        rgb = np.where(fill, grown / np.maximum(count, 1e-6), rgb)
        weight = np.where(fill, 1.0, weight)
    color[..., :3] = np.where(alpha >= 0.5, color[..., :3], rgb)
    return Picture(color, normal, orm, {'coverage': float(color[..., 3].mean()), 'cells': 2, 'rects': rects})
