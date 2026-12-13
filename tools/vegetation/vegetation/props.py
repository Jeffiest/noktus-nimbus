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


@dataclass
class Log:
    """A rough round log, for a pole rule (Rule::poles): radius about 1 round y, from 0 to 1 up it, laid along each of the game's fence
    boards and posts and as thick as each. Its girth wanders and it bows a little, as a split-rail fence's poles do; its sides' picture
    goes round it once (u) and up it (v, which the game runs on along a long pole); its cut ends (a primitive of their own) end grain."""
    sides: int = 7
    rings: int = 6
    wobble: float = 0.09            # its girth's wander, of its radius
    bow: float = 0.18               # how far it bows sideways at its middle, of its radius
    end_inset: float = 0.02         # its cut ends a little in from its ends, of its length


def log(seed: int, kind: Log) -> tuple[Mesh, Mesh, dict]:
    """Its sides (smooth, a seam where u comes round) and its two cut ends."""
    rng = np.random.default_rng(seed)
    sides, ends = Mesh(), Mesh()
    bumps = rng.normal(0.0, kind.wobble, (kind.rings, kind.sides))
    bumps[:, :] = 0.6 * bumps + 0.4 * np.roll(bumps, 1, axis=1)  # neighbours alike: a lump, not a spike
    bow_way = rng.uniform(0.0, 2.0 * math.pi)
    rings = []
    for i in range(kind.rings):
        y = kind.end_inset + (1.0 - 2.0 * kind.end_inset) * i / (kind.rings - 1)
        bow = kind.bow * math.sin(math.pi * y)
        centre = np.array([bow * math.cos(bow_way), y, bow * math.sin(bow_way)])
        row = []
        for j in range(kind.sides + 1):
            a = 2.0 * math.pi * j / kind.sides
            radius = 1.0 + bumps[i, j % kind.sides]
            out = np.array([math.cos(a), 0.0, math.sin(a)])
            # Where it bulges or pinches along, its normal tilts up or down the log (in its own unit, the game stretching it after).
            slope = 0.0 if i in (0, kind.rings - 1) else (bumps[i + 1, j % kind.sides] - bumps[i - 1, j % kind.sides]) / (2.0 / (kind.rings - 1))
            normal = _unit(out - np.array([0.0, slope * 0.02, 0.0]))
            row.append(sides.add(centre + radius * out, normal, (j / kind.sides, y), occlusion=1.0))
        rings.append((centre, row))
    for i in range(kind.rings - 1):
        a, b = rings[i][1], rings[i + 1][1]
        for j in range(kind.sides):
            sides.triangle(a[j], b[j], b[j + 1])
            sides.triangle(a[j], b[j + 1], a[j + 1])
    # The cut ends: a fan each, end grain round its middle.
    for i, facing in ((0, -1.0), (kind.rings - 1, 1.0)):
        centre, row = rings[i]
        middle = ends.add(centre, (0.0, facing, 0.0), (0.5, 0.5))
        edge = []
        for j in range(kind.sides):
            a = 2.0 * math.pi * j / kind.sides
            radius = 1.0 + bumps[i, j]
            edge.append(ends.add(centre + radius * np.array([math.cos(a), 0.0, math.sin(a)]), (0.0, facing, 0.0),
                                 (0.5 + 0.48 * math.cos(a), 0.5 + 0.48 * math.sin(a))))
        for j in range(kind.sides):
            if facing > 0:
                ends.triangle(middle, edge[(j + 1) % kind.sides], edge[j])
            else:
                ends.triangle(middle, edge[j], edge[(j + 1) % kind.sides])
    return sides, ends, {'triangles': sides.triangles + ends.triangles}


@dataclass
class Wood:
    """Weathered rails and posts as Norune's are painted: grey-brown wood, its bark mostly worn off, split and checked along its grain."""
    light: tuple[int, int, int] = (112, 102, 84)
    dark: tuple[int, int, int] = (50, 44, 36)
    roughness: float = 0.8


def paint_log_sides(seed: int, kind: Wood, size: int = 256) -> Picture:
    """A log's sides, tiling both ways: its grain and checks along it (v), knots here and there."""
    rng = np.random.default_rng(seed)
    ys, xs = np.mgrid[0:size, 0:size].astype(np.float32) / size
    warp = _value_noise(rng, size, 6) * 2.0 - 1.0
    fine = _value_noise(rng, size, 48)
    coarse = _value_noise(rng, size, 4)
    grain = 0.5 + 0.5 * np.sin(2.0 * math.pi * (xs * 23.0 + 0.6 * warp))
    checks = np.clip(1.0 - np.abs(((xs * 9.0 + 0.25 * warp) % 1.0) - 0.5) * 30.0, 0.0, 1.0) * (fine > 0.45)
    knots = np.zeros((size, size), np.float32)
    for _ in range(3):
        cx, cy, r = rng.uniform(0, 1), rng.uniform(0, 1), rng.uniform(0.025, 0.05)
        dx = np.minimum(np.abs(xs - cx), 1.0 - np.abs(xs - cx))
        dy = np.minimum(np.abs(ys - cy), 1.0 - np.abs(ys - cy)) * 0.6
        knots = np.maximum(knots, np.clip(1.0 - np.sqrt(dx * dx + dy * dy) / r, 0.0, 1.0))
    height = 0.5 * grain + 0.3 * fine - 0.7 * checks - 0.4 * knots
    light = srgb_to_linear(np.array(kind.light) / 255.0)
    dark = srgb_to_linear(np.array(kind.dark) / 255.0)
    colour = dark + (light - dark) * np.clip(0.35 + 0.45 * grain + 0.3 * (coarse - 0.5) - 0.6 * checks - 0.5 * knots, 0.0, 1.0)[..., None]
    colour = painterly(colour, seed, 0.7, tiling=True)
    alpha = np.ones((size, size), np.float32)
    normal = normal_from_height(height, alpha, strength=size / 48.0)
    occlusion = np.clip(1.0 - 0.5 * checks - 0.2 * knots, 0.0, 1.0)
    roughness = np.full_like(alpha, kind.roughness)
    color_out = np.concatenate([linear_to_srgb(np.clip(colour, 0.0, 1.0)), alpha[..., None]], -1)
    normal_out = np.concatenate([normal * 0.5 + 0.5, alpha[..., None]], -1)
    orm = np.stack([occlusion, roughness, np.zeros_like(alpha), alpha], -1)
    return Picture(color_out, normal_out, orm)


def paint_log_end(seed: int, kind: Wood, size: int = 128) -> Picture:
    """A log's cut end: its growth rings round its middle, a split or two out from it, darker at its rim."""
    rng = np.random.default_rng(seed)
    ys, xs = np.mgrid[0:size, 0:size].astype(np.float32) / size - 0.5
    r = np.sqrt(xs * xs + ys * ys) / 0.5
    angle = np.arctan2(ys, xs)
    wobble = _value_noise(rng, size, 6) * 0.06
    rings = 0.5 + 0.5 * np.sin(2.0 * math.pi * (r + wobble) * 9.0)
    splits = np.zeros_like(r)
    for _ in range(2):
        a = rng.uniform(-math.pi, math.pi)
        splits = np.maximum(splits, np.clip(1.0 - np.abs(np.angle(np.exp(1j * (angle - a)))) * 25.0, 0.0, 1.0) * (r > 0.15))
    light = srgb_to_linear(np.array(kind.light) / 255.0) * 1.1
    dark = srgb_to_linear(np.array(kind.dark) / 255.0)
    colour = dark + (light - dark) * np.clip(0.4 + 0.4 * rings - 0.7 * splits - 0.5 * np.clip(r - 0.85, 0, 1) * 6.0, 0.0, 1.0)[..., None]
    colour = painterly(colour, seed, 0.5)
    alpha = np.ones((size, size), np.float32)
    height = 0.3 * rings - 0.8 * splits
    normal = normal_from_height(height, alpha, strength=size / 64.0)
    orm = np.stack([np.clip(1.0 - 0.5 * splits, 0, 1), np.full_like(alpha, kind.roughness), np.zeros_like(alpha), alpha], -1)
    color_out = np.concatenate([linear_to_srgb(np.clip(colour, 0.0, 1.0)), alpha[..., None]], -1)
    normal_out = np.concatenate([normal * 0.5 + 0.5, alpha[..., None]], -1)
    return Picture(color_out, normal_out, orm)


@dataclass
class Lashing:
    """Rope lashed round a post where a rail meets it (a pole rule's "lashing"): a short band round y (radius 1, the post's, 0 to 1 up it,
    the rail's thickness twice), bulging at its middle; its wraps and their twist painted (paint_rope) and in its normal map."""
    sides: int = 8
    clear: float = 0.15             # how far out from the post it stands, of the post's radius (past the log's bumps)
    bulge: float = 0.05             # how much more at its middle


def lashing(seed: int, kind: Lashing) -> tuple[Mesh, dict]:
    mesh = Mesh()
    rows = []
    for i, (y, out) in enumerate(((0.0, 1.0 + kind.clear), (0.5, 1.0 + kind.clear + kind.bulge), (1.0, 1.0 + kind.clear))):
        row = []
        for j in range(kind.sides + 1):
            a = 2.0 * math.pi * j / kind.sides
            direction = np.array([math.cos(a), 0.0, math.sin(a)])
            row.append(mesh.add(out * direction + np.array([0.0, y, 0.0]), direction, (j / kind.sides * 2.0, y), occlusion=0.85 if i != 1 else 1.0))
        rows.append(row)
    for i in range(2):
        a, b = rows[i], rows[i + 1]
        for j in range(kind.sides):
            mesh.triangle(a[j], b[j], b[j + 1])
            mesh.triangle(a[j], b[j + 1], a[j + 1])
    return mesh, {'triangles': mesh.triangles}


@dataclass
class Rope:
    """Hemp rope, its wraps round and round, each twisted of strands, darkened by weather."""
    light: tuple[int, int, int] = (132, 112, 80)
    dark: tuple[int, int, int] = (58, 48, 34)
    wraps: int = 5                  # wraps up the picture
    roughness: float = 0.9


def paint_rope(seed: int, kind: Rope, size: int = 128) -> Picture:
    """Rope wrapped round (u round, v up): a band each wrap, its twist's strands slanting across it, dark between the wraps."""
    rng = np.random.default_rng(seed)
    ys, xs = np.mgrid[0:size, 0:size].astype(np.float32) / size
    fine = _value_noise(rng, size, 32)
    wrap = (ys * kind.wraps + 0.15 * np.sin(2.0 * math.pi * xs)) % 1.0
    across = np.sin(math.pi * wrap)                                  # round across each wrap
    strands = 0.5 + 0.5 * np.sin(2.0 * math.pi * (xs * 12.0 + wrap * 1.6))
    height = 0.7 * across + 0.25 * strands * across + 0.1 * fine
    light = srgb_to_linear(np.array(kind.light) / 255.0)
    dark = srgb_to_linear(np.array(kind.dark) / 255.0)
    colour = dark + (light - dark) * np.clip(0.15 + 0.6 * across + 0.25 * strands * across + 0.2 * (fine - 0.5), 0.0, 1.0)[..., None]
    colour = painterly(colour, seed, 0.5, tiling=True)
    alpha = np.ones((size, size), np.float32)
    normal = normal_from_height(height, alpha, strength=size / 24.0)
    orm = np.stack([np.clip(0.45 + 0.55 * across, 0.0, 1.0), np.full_like(alpha, kind.roughness), np.zeros_like(alpha), alpha], -1)
    color_out = np.concatenate([linear_to_srgb(np.clip(colour, 0.0, 1.0)), alpha[..., None]], -1)
    normal_out = np.concatenate([normal * 0.5 + 0.5, alpha[..., None]], -1)
    return Picture(color_out, normal_out, orm)


@dataclass
class TrunkBark:
    """A tree's trunk from its foot (the picture's top row, v 0) to its crown (its bottom row, v 1) once, tiling round it (u): long strips up it split by
    sharp dark fissures that wander, broken across into long plates here and there, each plate a shade of its own with pale flecks; moss over
    its foot, its edge ragged, and in some fissures above; the crown's shade in its occlusion (the renderer casts its real shadow; the game
    painted it into its colour). Norune's trunks' band of its tree picture, painted anew."""
    light: tuple[int, int, int] = (205, 195, 170)  # the plates' pale grey-beige
    dark: tuple[int, int, int] = (14, 12, 10)      # the fissures
    moss: tuple[int, int, int] = (128, 152, 44)    # the foot's yellow-green moss
    strips: int = 22                               # round the trunk (a whole number, so it tiles)
    plates: float = 9.0                            # a strip's plates up the trunk, about
    foot: float = 0.2                              # how far up it the moss reaches, of its height
    crown: float = 0.15                            # how far down from its top the crown's shade reaches
    roughness: float = 0.9


def paint_trunk_bark(seed: int, kind: TrunkBark, width: int = 512, height: int = 1024) -> Picture:
    """A trunk's bark (TrunkBark), width round it by height up it."""
    assert height % width == 0, 'its height a whole number of its widths, for its noises taken from square ones'
    rng = np.random.default_rng(seed)
    step = height // width

    def noise(cells: int) -> np.ndarray:
        # Square and tiling, every step'th column kept: still tiling round the trunk.
        return _value_noise(rng, height, cells)[:, ::step]

    warp = (noise(5) - 0.5) * 1.6 + (noise(24) - 0.5) * 0.35
    width_noise = noise(20)
    fine = noise(160)
    mottle = noise(48)
    coarse = noise(10)
    edge = noise(28)
    # Streaks along the grain, up the trunk: a fine noise drawn out eight times up it, between its rows.
    grain = noise(200)
    rows = np.arange(height, dtype=np.float32) / 8.0
    r0 = np.floor(rows).astype(int)
    blend = (rows - r0)[:, None]
    fibres = grain[r0 % height] * (1 - blend) + grain[(r0 + 1) % height] * blend
    jag = noise(64)
    strip_offset = rng.random(kind.strips)
    strip_depth = 0.45 + 0.55 * rng.random(kind.strips)
    strip_length = 0.7 + 0.6 * rng.random(kind.strips)
    plate_tone = rng.random((kind.strips, int(kind.plates * 2) + 2))
    ys, xs = np.mgrid[0:height, 0:width].astype(np.float32)
    ys, xs = ys / height, xs / width
    across = xs * kind.strips + warp
    strip = np.floor(across).astype(int) % kind.strips
    phase = across - np.floor(across)
    # The fissure where two strips meet: sharp, dark, its width wandering.
    from_fissure = np.minimum(phase, 1.0 - phase)
    fissure = (1.0 - np.clip(from_fissure / (0.1 + 0.25 * width_noise), 0, 1) ** 0.6) * strip_depth[np.where(phase < 0.5, strip, (strip + 1) % kind.strips)]
    # Plates: each strip broken across at its own heights.
    up = ys * kind.plates * strip_length[strip] + strip_offset[strip] + (jag - 0.5) * 0.25
    plate = np.floor(up).astype(int)
    from_break = np.minimum(up - plate, 1.0 - (up - plate))
    dome = 1.0 - np.abs(phase - 0.5) * 2.0
    crack = (1.0 - np.clip(from_break / 0.03, 0, 1)) * (plate_tone[strip, (plate + 1) % plate_tone.shape[1]] > 0.35) * np.clip(dome * 2.5 - 0.3 + (jag - 0.5), 0, 1)
    own = plate_tone[strip, plate % plate_tone.shape[1]]
    flecks = np.clip((fine - 0.7) * 5.0, 0, 1)
    # Each plate's shade, its streaks and flecks spread wide (the game's bark is high in contrast: pale plates, near-black fissures).
    tone = np.clip(0.05 + 0.75 * own + 0.25 * mottle + 0.6 * flecks + 0.15 * dome + 0.6 * (fibres - 0.5), 0, 1) ** 1.7 * (1.0 - 0.95 * np.maximum(fissure, crack))
    light = srgb_to_linear(np.array(kind.light) / 255.0)
    dark = srgb_to_linear(np.array(kind.dark) / 255.0)
    moss = srgb_to_linear(np.array(kind.moss) / 255.0)
    colour = dark + (light - dark) * tone[..., None]
    relief = 0.5 * dome + 0.2 * fine + 0.15 * own - 0.7 * np.maximum(fissure, 0.6 * crack)
    # The foot's moss, its edge ragged, thinning up it; a little in the fissures above.
    foot = np.clip((kind.foot - ys) / kind.foot + (edge - 0.5) * 1.1 + (fine - 0.5) * 0.4, 0, 1) ** 0.6
    in_fissures = np.clip((coarse - 0.62) * 3.0, 0, 1) * fissure * 0.7
    mossy = np.clip(foot + in_fissures, 0, 1)
    moss_colour = moss * (0.7 + 1.1 * mottle * (0.5 + 0.5 * fine))[..., None]  # bright, spotty, as the game's
    colour = colour + (moss_colour - colour) * mossy[..., None]
    relief = relief * (1 - 0.7 * mossy) + mossy * (0.4 + 0.4 * mottle)
    alpha = np.ones((height, width), np.float32)
    normal = normal_from_height(relief, alpha, strength=width / 30.0)
    shade = np.clip((ys - (1.0 - kind.crown)) / kind.crown, 0, 1)
    occlusion = np.clip(0.5 + 0.5 * np.maximum(1.0 - fissure, mossy), 0, 1) * (1.0 - 0.45 * shade)
    colour = painterly(colour, seed, 0.35, tiling=True)
    color_out = np.concatenate([linear_to_srgb(np.clip(colour, 0, 1)), alpha[..., None]], -1)
    normal_out = np.concatenate([normal * 0.5 + 0.5, alpha[..., None]], -1)
    orm = np.stack([occlusion, np.full_like(alpha, kind.roughness), np.zeros_like(alpha), alpha], -1)
    return Picture(color_out, normal_out, orm)


def paint_plain(seed: int, roughness: float = 0.85, size: int = 8) -> Picture:
    """A rule's material whose meshes draw in the game's own picture and the maps derived from it (a rock rule's): only its roughness and
    look its own, plain and flat."""
    del seed
    color = np.ones((size, size, 4)) * np.array([0.5, 0.5, 0.5, 1.0])
    normal = np.ones((size, size, 4)) * np.array([0.5, 0.5, 1.0, 1.0])
    orm = np.ones((size, size, 4)) * np.array([1.0, roughness, 0.0, 1.0])
    return Picture(color, normal, orm)


def rope_length(sides: int = 6) -> tuple[Mesh, dict]:
    """One length of rope for a pole rule (radius 1 round y, 0 to 1 up it, open at its ends, which meet the next length's): its picture round
    it once (u) and along it (v, run on along each length by the game)."""
    mesh = Mesh()
    rows = []
    for y in (0.0, 1.0):
        row = []
        for j in range(sides + 1):
            a = 2.0 * math.pi * j / sides
            direction = np.array([math.cos(a), 0.0, math.sin(a)])
            row.append(mesh.add(direction + np.array([0.0, y, 0.0]), direction, (j / sides, y)))
        rows.append(row)
    a, b = rows
    for j in range(sides):
        mesh.triangle(a[j], b[j], b[j + 1])
        mesh.triangle(a[j], b[j + 1], a[j + 1])
    return mesh, {'triangles': mesh.triangles}
