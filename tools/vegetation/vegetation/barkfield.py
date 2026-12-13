"""Bark painted from a relief: a heightfield of real bark (long plates split by deep winding furrows, fibrous ridges on them, a fine
crust), its colour, normal map and ambient occlusion all worked out from it, so the crevices darken and the
ridges catch the light as a real bark's do; tiling both ways, laid at a real density on our own trunks. No moss in it: moss is a layer of
its own (MossLayer), laid over what wants it (a trunk's foot, a log, a rock)."""

from __future__ import annotations

import math
from dataclasses import dataclass

import numpy as np

from .colour import linear_to_srgb, srgb_to_linear
from .paint import Picture


@dataclass
class BarkRelief:
    """A tree's bark as a relief: furrows winding up the trunk where a noise drawn out up it crosses its middle (plates of them round a
    tile, stretch times fewer up it), joining and parting as a real bark's do, as wide as fissure of the noise's swing; the plates between
    them rough, finer shallower furrows in them here and there, broken across now and then, fibres up them and a fine crust; the furrows
    as deep as depth (of a tile's side). Coloured from it: the furrows' dark, the plates' light, the hollows darker still as the sky can't
    reach them."""
    plates: int = 10                               # furrows round a tile, a whole number so it tiles
    stretch: int = 5                               # how many times longer a plate's run is than wide
    fissure: float = 0.26                          # the furrows' width, of the noise's swing
    depth: float = 0.05                            # the furrows' depth, of a tile's side
    meander: float = 0.12                          # how far the furrows wander sideways, of a tile's side about
    light: tuple[int, int, int] = (146, 130, 102)  # the plates' faces
    dark: tuple[int, int, int] = (30, 24, 17)      # deep in the furrows
    roughness: float = 0.9
    normal_depth: float | None = None              # the normal map's furrows' depth, if shallower than depth (strong light from above
                                                   # flares on steep furrows' walls as thin bright lines)


def _horizon_occlusion(height: np.ndarray, depth_px: float, directions: int = 8, reach: tuple[int, ...] = (1, 2, 4, 8, 16, 32)) -> np.ndarray:
    """How open to the sky each texel of a tiling heightfield (0 to 1, depth_px texels from its lowest to its highest) is: for each of a few
    directions the steepest rise seen within reach, its sine taken from the sky (horizon-based ambient occlusion)."""
    h = height * depth_px
    occluded = np.zeros_like(height)
    for k in range(directions):
        a = 2.0 * math.pi * k / directions
        dx, dy = math.cos(a), math.sin(a)
        steepest = np.zeros_like(height)
        for r in reach:
            shifted = np.roll(np.roll(h, -int(round(dy * r)), 0), -int(round(dx * r)), 1)
            steepest = np.maximum(steepest, (shifted - h) / r)
        occluded += steepest / np.sqrt(1.0 + steepest * steepest)
    return np.clip(1.0 - occluded / directions, 0.0, 1.0)


def _blur_wrap(image: np.ndarray, radius: int) -> np.ndarray:
    """A box blur that wraps (for tiling pictures), three passes."""
    out = image.astype(np.float32)
    for _ in range(3):
        acc = np.zeros_like(out)
        for d in range(-radius, radius + 1):
            acc += np.roll(out, d, 0)
        out = acc / (2 * radius + 1)
        acc = np.zeros_like(out)
        for d in range(-radius, radius + 1):
            acc += np.roll(out, d, 1)
        out = acc / (2 * radius + 1)
    return out


def _gradient(rng: np.random.Generator, size: int, across: int, up: int, warp_x=None, warp_y=None) -> np.ndarray:
    """A gradient noise over size by size, about -1 to 1, tiling both ways: across cells round it and up cells along it, the place looked
    up moved by warp (in cells). Smoother and less blocky than a lattice of values, its features round rather than square."""
    angle = rng.random((up, across)) * 2.0 * math.pi
    gx, gy = np.cos(angle), np.sin(angle)
    ys, xs = np.mgrid[0:size, 0:size].astype(np.float32)
    fx = xs / size * across + (0.0 if warp_x is None else warp_x)
    fy = ys / size * up + (0.0 if warp_y is None else warp_y)
    x0, y0 = np.floor(fx), np.floor(fy)
    tx, ty = fx - x0, fy - y0
    x0, y0 = x0.astype(int), y0.astype(int)

    def corner(ix, iy, dx, dy):
        i, j = ix % across, iy % up
        return gx[j, i] * dx + gy[j, i] * dy

    sx = tx * tx * tx * (tx * (tx * 6 - 15) + 10)
    sy = ty * ty * ty * (ty * (ty * 6 - 15) + 10)
    low = corner(x0, y0, tx, ty) * (1 - sx) + corner(x0 + 1, y0, tx - 1, ty) * sx
    high = corner(x0, y0 + 1, tx, ty - 1) * (1 - sx) + corner(x0 + 1, y0 + 1, tx - 1, ty - 1) * sx
    return (low * (1 - sy) + high * sy) * 1.41


def _fbm(rng: np.random.Generator, size: int, across: int, up: int, octaves: int = 4, gain: float = 0.5, warp_x=None, warp_y=None) -> np.ndarray:
    """Octaves of _gradient, each twice as fine and gain as strong as the last, about -1 to 1, tiling both ways."""
    out = np.zeros((size, size), np.float32)
    strength, total = 1.0, 0.0
    for octave in range(octaves):
        m = 2 ** octave
        out += strength * _gradient(rng, size, across * m, up * m, None if warp_x is None else warp_x * m, None if warp_y is None else warp_y * m)
        total += strength
        strength *= gain
    return out / total


def bark_height(seed: int, kind: BarkRelief, size: int) -> tuple[np.ndarray, np.ndarray]:
    """The bark's relief (0 to 1) and how far each texel is up a plate from its furrow (0 in it, 1 on the plate), size a side, tiling both
    ways."""
    rng = np.random.default_rng(seed)
    up = max(1, round(kind.plates / kind.stretch))
    # The furrows' broad meander, then the noise whose middle they follow, drawn out up the trunk.
    warp_x = kind.meander * _fbm(rng, size, 3, 2, 3)
    warp_y = 0.2 * _fbm(rng, size, 3, 2, 3)
    swing = np.abs(_fbm(rng, size, kind.plates, up, 4, 0.45, warp_x * kind.plates / 3.0, warp_y))
    width = kind.fissure * (0.6 + 0.8 * (0.5 + 0.5 * _fbm(rng, size, 4, 2, 2)))  # each furrow's width wandering
    plate = 1.0 - (1.0 - np.clip(swing / width, 0.0, 1.0)) ** 2.2  # off the furrow's floor steeply, flat-topped
    dome = np.clip(swing / 0.6, 0.0, 1.0) ** 0.5
    # Finer shallower furrows in the plates, here and there.
    fine = np.clip(np.abs(_fbm(rng, size, kind.plates * 3, max(1, up * 2), 3, 0.5, warp_x * kind.plates, warp_y * 2)) / 0.1, 0.0, 1.0) ** 0.8
    fine = 1.0 - (1.0 - fine) * np.clip(_fbm(rng, size, kind.plates, up * 2, 2) * 3.0 + 0.3, 0.0, 1.0)
    # Breaks across the plates now and then.
    breaks = np.clip(np.abs(_fbm(rng, size, max(1, kind.plates // 2), kind.plates * 2, 3)) / 0.2, 0.0, 1.0) ** 0.6
    breaks = 1.0 - (1.0 - breaks) * np.clip(_fbm(rng, size, kind.plates, max(1, kind.plates // 2), 2) * 4.0 - 1.3, 0.0, 1.0)
    fibres = _fbm(rng, size, kind.plates * 14, max(2, up * 6), 3, 0.5, warp_x * kind.plates * 4.0, None)
    crust = _fbm(rng, size, 96, 96, 3, 0.55)
    lumps = _fbm(rng, size, 20, 12, 3, 0.5)
    height = plate * (0.55 + 0.25 * dome) * (0.75 + 0.25 * fine) * (0.7 + 0.3 * breaks) + plate * (0.06 * fibres + 0.09 * lumps)
    height = height + 0.05 * crust + 0.05 * (1.0 - plate) * crust  # the furrows' floors rough too
    height = (height - height.min()) / (height.max() - height.min())
    return height.astype(np.float32), plate.astype(np.float32)


def relief_normal(height: np.ndarray, depth_px: float) -> np.ndarray:
    """A tiling heightfield's normal map (x right, y up the picture, z out), its slopes wrapping round the tile's edges."""
    h = height * depth_px
    dx = (np.roll(h, -1, 1) - np.roll(h, 1, 1)) * 0.5
    dy = (np.roll(h, -1, 0) - np.roll(h, 1, 0)) * 0.5
    normal = np.stack([-dx, dy, np.ones_like(h)], -1)
    return normal / np.linalg.norm(normal, axis=-1, keepdims=True)


def paint_bark_relief(seed: int, kind: BarkRelief, size: int = 1024) -> Picture:
    """A tiling bark (BarkRelief), size a side: its colour, normal map and occlusion all from its relief."""
    rng = np.random.default_rng(seed + 500)
    height, plate = bark_height(seed, kind, size)
    occlusion = _horizon_occlusion(height, kind.depth * size)
    cavity = np.clip((height - _blur_wrap(height, 4)) * 5.0 + 0.5, 0.0, 1.0)  # ridges' edges lighter, hollows darker
    mottle = 0.5 + 0.5 * _fbm(rng, size, 6, 6, 4)
    grey = 0.5 + 0.5 * _fbm(rng, size, 3, 3, 3)
    light = srgb_to_linear(np.array(kind.light) / 255.0)
    dark = srgb_to_linear(np.array(kind.dark) / 255.0)
    tone = np.clip(0.3 * plate ** 2 + 0.7 * height ** 0.9 + 0.25 * (cavity - 0.5) + 0.2 * (mottle - 0.5), 0.0, 1.0)
    colour = dark + (light - dark) * tone[..., None]
    colour = colour * (0.45 + 0.55 * occlusion)[..., None]  # the hollows darkened as the sky can't reach them
    colour = colour * (1.0 + 0.25 * (grey - 0.5)[..., None] * np.array([1.0, 0.6, -0.4]))  # here greyer, there a warmer brown
    alpha = np.ones((size, size), np.float32)
    normal = relief_normal(height, (kind.depth if kind.normal_depth is None else kind.normal_depth) * size)
    color_out = np.concatenate([linear_to_srgb(np.clip(colour, 0, 1)), alpha[..., None]], -1)
    normal_out = np.concatenate([normal * 0.5 + 0.5, alpha[..., None]], -1)
    orm = np.stack([occlusion, np.full_like(alpha, kind.roughness), np.zeros_like(alpha), alpha], -1)
    return Picture(color_out.astype(np.float32), normal_out.astype(np.float32), orm.astype(np.float32))


@dataclass
class MossLayer:
    """Moss as a layer of its own, cut out where it isn't (its alpha), to lay over what wants it (a trunk's foot, a log, a rock): small
    cushions packed into clumps, each cushion domed and stippled with its fronds; as a skirt (a trunk's foot) thick at its foot (the
    picture's top row, v 0) and thinning up it to a ragged edge, none at its top; tiling round (and, not a skirt, up) it."""
    moss: tuple[int, int, int] = (110, 124, 46)    # the cushions' tops, in the light
    dark: tuple[int, int, int] = (26, 34, 12)      # deep between the fronds
    cover: float = 0.8                             # how much of it the moss covers where densest
    reach: float = 0.85                            # a skirt: how far up it the ragged edge reaches, about
    skirt: bool = True
    roughness: float = 0.95


def _domes(rng: np.random.Generator, size: int, cells: int, jitter: float = 0.8) -> np.ndarray:
    """Cushions packed over size by size, tiling both ways: a point jittered in each of cells by cells, a dome round each (as tall as it's
    wide, each its own size), the tallest at each texel; 0 between them, about 1 on a dome's crown."""
    cell = size / cells
    jit = (rng.random((cells, cells, 2)) - 0.5) * jitter
    centre = np.stack([np.arange(cells)[:, None] + 0.5 + jit[..., 0], np.arange(cells)[None, :] + 0.5 + jit[..., 1]], -1).astype(np.float32)  # in cells: y, x
    radius = (0.55 + 0.35 * rng.random((cells, cells))).astype(np.float32)
    tall = (0.7 + 0.3 * rng.random((cells, cells))).astype(np.float32)
    ys, xs = np.mgrid[0:size, 0:size].astype(np.float32) / cell
    iy, ix = np.floor(ys).astype(int), np.floor(xs).astype(int)
    out = np.zeros((size, size), np.float32)
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            cy, cx = iy + dy, ix + dx
            wy, wx = cy % cells, cx % cells
            # The point's place unwrapped: its neighbouring cell's own (past the tile's edge, the wrapped cell's) plus its jitter.
            py = cy + centre[wy, wx, 0] - wy
            px = cx + centre[wy, wx, 1] - wx
            d = np.hypot(ys - py, xs - px) / radius[wy, wx]
            out = np.maximum(out, tall[wy, wx] * np.sqrt(np.clip(1.0 - d * d, 0.0, 1.0)))
    return out


def paint_moss_layer(seed: int, kind: MossLayer, width: int = 1024, height: int = 1024) -> Picture:
    """A layer of moss (MossLayer), width round by height up: its colour, its alpha (cut out at 0.5), its relief's normal map and
    occlusion, all from one heightfield. A mat of packed cushions (two sizes of domes, the small on the large, and a fine fuzz of shoots
    over them), lumpy and thick in its clumps and broken into holes where the bark shows through, its edges the cushions' own; their tops
    lit, the crevices between them deep. Its fields are square and tiling, every width/height'th row of them kept (still tiling round
    it)."""
    assert width % height == 0
    step = width // height
    rng = np.random.default_rng(seed)

    def noise(cells: int, octaves: int = 3) -> np.ndarray:
        return (0.5 + 0.5 * _fbm(rng, width, cells, cells, octaves))[::step, :]

    big = _domes(rng, width, 22)[::step, :]
    small = _domes(rng, width, 70)[::step, :]
    grains = _domes(rng, width, 190, 1.0)[::step, :]  # the shoots' tips, a granular fuzz over the cushions
    fuzz = 0.6 * grains + 0.4 * noise(300, 2)
    # Where the mat lies: clumps of it, holes between, their edges wandering.
    warp = noise(10) - 0.5
    clumps = 0.6 * noise(5) + 0.4 * noise(14) + 0.25 * warp
    ys = np.mgrid[0:height, 0:width][0].astype(np.float32) / height
    cover = kind.cover * (0.5 + 1.4 * (clumps - 0.5)) + 0.5 * (1.0 - kind.cover)
    if kind.skirt:
        # Thick at its foot (the picture's top row), thinning up it to a ragged edge, none at its top.
        edge = (kind.reach - ys) / kind.reach + (noise(4) - 0.5) * 1.0 + (noise(16) - 0.5) * 0.4
        cover = cover * np.clip(edge * 2.0, 0.0, 1.0) * np.clip((1.0 - ys) * 10.0, 0.0, 1.0) + 0.22 * np.clip(edge * 2.0, 0.0, 1.0)
        # None past 0.85 of the way up whatever its noises do: what lays it (crowns::TrunkMoss, BarkMesh, OvergrownMoss) stops there.
        cover = cover * np.clip((0.85 - ys) / 0.05, 0.0, 1.0)
    # The mat's thickness: rising from its edge, so cushions at its rim are lower and break up into the bark.
    mat = np.clip((cover - 0.5) * 3.0, 0.0, 1.0)
    surface = 0.5 * big + 0.3 * small + 0.2 * fuzz
    relief = mat * (0.35 + 0.65 * surface)
    alpha = (relief > 0.22).astype(np.float32)
    relief = np.where(alpha > 0, relief, 0.0).astype(np.float32)
    moss = srgb_to_linear(np.array(kind.moss) / 255.0)
    dark = srgb_to_linear(np.array(kind.dark) / 255.0)
    occlusion = _horizon_occlusion(relief, 0.03 * width, reach=(1, 2, 4, 8, 16))
    # Lit on the cushions' crowns, dark in the crevices between them; the shoots' tips catching the light.
    tone = np.clip(0.05 + 0.7 * (0.55 * big + 0.45 * small) * mat + 0.45 * (fuzz - 0.4), 0.0, 1.0)
    colour = dark + (moss - dark) * tone[..., None]
    colour = colour * (1.0 + 0.3 * (noise(8, 2) - 0.5)[..., None] * np.array([0.7, 0.25, -0.9]))  # here yellower, there a deeper green
    colour = colour * (0.35 + 0.65 * occlusion)[..., None]
    normal = relief_normal(_blur_wrap(relief, 1), 0.03 * width)
    color_out = np.concatenate([linear_to_srgb(np.clip(colour, 0, 1)), alpha[..., None]], -1)
    normal_out = np.concatenate([normal * 0.5 + 0.5, alpha[..., None]], -1)
    orm = np.stack([occlusion, np.full_like(alpha, kind.roughness), np.zeros_like(alpha), alpha], -1)
    return Picture(color_out.astype(np.float32), normal_out.astype(np.float32), orm.astype(np.float32))


@dataclass
class LichenLayer:
    """Lichen as a layer of its own, cut out where it isn't (its alpha), as MossLayer is: foliose rosettes on stone, each a ring of rounded,
    crinkled lobes lying flat with raised rims and veins out from its heart, overlapping where they grow together; a granular crust of
    smaller ones and specks between; thick at its foot (the picture's top row, v 0) and breaking up towards a ragged edge, none past 0.85."""
    light: tuple[int, int, int] = (150, 158, 122)  # the lobes' rims, in the light
    dark: tuple[int, int, int] = (28, 32, 22)      # deep under the lobes
    cover: float = 0.65                            # how much of it the lichen covers where densest
    reach: float = 0.8                             # how far up it the ragged edge reaches, about
    roughness: float = 0.95


def _rosettes(rng: np.random.Generator, size: int, cells: int, rows: int) -> tuple[np.ndarray, np.ndarray]:
    """Foliose rosettes over size by rows (a share of size up), tiling round: one jittered in each cell (cells round), its scalloped edge of
    its own lobes, its height a flat plate rising to its lobes' rims and veined out from its heart; the tallest at each texel, and how far in
    from its rosette's edge each texel is (0 outside, 1 at its heart)."""
    cell = size / cells
    up = max(1, int(round(rows / cell)))
    jit = (rng.random((up, cells, 2)) - 0.5) * 0.8
    radius = (0.45 + 0.5 * rng.random((up, cells))).astype(np.float32)
    lobes = rng.integers(6, 12, (up, cells))
    phase = (rng.random((up, cells)) * 2.0 * math.pi).astype(np.float32)
    ys, xs = np.mgrid[0:rows, 0:size].astype(np.float32) / cell
    iy, ix = np.floor(ys).astype(int), np.floor(xs).astype(int)
    height = np.zeros((rows, size), np.float32)
    inside = np.zeros((rows, size), np.float32)
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            cy, cx = iy + dy, ix + dx
            wy, wx = np.clip(cy, 0, up - 1), cx % cells
            py = cy + 0.5 + jit[wy, wx, 0]
            px = cx + 0.5 + jit[wy, wx, 1]
            ddx, ddy = xs - px, ys - py
            d = np.hypot(ddx, ddy)
            theta = np.arctan2(ddy, ddx)
            k = lobes[wy, wx]
            scallop = 0.78 + 0.22 * np.abs(np.cos(0.5 * k * theta + phase[wy, wx])) ** 0.5  # its lobes' rounded margins
            r = radius[wy, wx] * scallop
            t = d / np.maximum(r, 1e-3)                                     # 0 at its heart, 1 at its edge
            lobe_t = np.abs(np.sin(0.5 * k * theta + phase[wy, wx]))       # 0 down a lobe's middle, 1 between lobes
            plate = 0.55 + 0.25 * t ** 3 + 0.05 * np.cos(t * 9.0) * (1.0 - t) - 0.15 * (1.0 - lobe_t) * (1.0 - t)  # rims, rings, veins
            here = np.where(t < 1.0, plate * (0.75 + 0.25 * radius[wy, wx]), 0.0)
            height = np.maximum(height, here)
            inside = np.maximum(inside, np.clip(1.0 - t, 0.0, 1.0))
    return height, inside


def paint_lichen_layer(seed: int, kind: LichenLayer, width: int = 1024, height: int = 1024) -> Picture:
    """A layer of lichen (LichenLayer), width round by height up: its colour, alpha (cut out at 0.5), normal map and occlusion, from one
    heightfield of rosettes in two sizes and a granular crust."""
    rng = np.random.default_rng(seed)

    def noise(cells: int, octaves: int = 3) -> np.ndarray:
        step = width // height
        return (0.5 + 0.5 * _fbm(rng, width, cells, cells, octaves))[::step, :][:height]

    big, big_in = _rosettes(rng, width, 9, height)
    small, small_in = _rosettes(rng, width, 26, height)
    crust = (_domes(rng, width, 160, 1.0)[:height] if width == height else _domes(rng, width, 160, 1.0)[::width // height, :])
    ys = np.mgrid[0:height, 0:width][0].astype(np.float32) / height
    edge = (kind.reach - ys) / kind.reach + (noise(4) - 0.5) * 0.9 + (noise(14) - 0.5) * 0.4
    cover = kind.cover * np.clip(edge * 1.6, 0.0, 1.0) * np.clip((0.85 - ys) / 0.05, 0.0, 1.0)
    patches = 0.6 * noise(6) + 0.4 * noise(18)  # where it grows: patches with the stone between
    keep_big = patches < cover * 0.75
    keep_small = 0.5 * patches + 0.5 * noise(30) < cover * 0.85
    relief = np.maximum(np.where(keep_big, big, 0.0), np.where(keep_small, small * 0.8, 0.0))
    specks = np.where((crust > 0.75) & (noise(20) < cover * 0.8), 0.35 * crust, 0.0)
    relief = np.maximum(relief, specks).astype(np.float32)
    alpha = (relief > 0.2).astype(np.float32)
    relief = np.where(alpha > 0, relief + 0.05 * (noise(200, 2) - 0.5), 0.0).astype(np.float32)
    light = srgb_to_linear(np.array(kind.light) / 255.0)
    dark = srgb_to_linear(np.array(kind.dark) / 255.0)
    occlusion = _horizon_occlusion(relief, 0.02 * width, reach=(1, 2, 4, 8))
    tone = np.clip(0.25 + 0.75 * relief + 0.15 * (noise(40, 2) - 0.5), 0.0, 1.0)
    colour = dark + (light - dark) * tone[..., None]
    colour = colour * (1.0 + 0.25 * (noise(7, 2) - 0.5)[..., None] * np.array([0.5, 0.2, -0.6]))  # here yellower, there greyer
    colour = colour * (0.4 + 0.6 * occlusion)[..., None]
    normal = relief_normal(_blur_wrap(relief, 1), 0.02 * width)
    color_out = np.concatenate([linear_to_srgb(np.clip(colour, 0, 1)), alpha[..., None]], -1)
    normal_out = np.concatenate([normal * 0.5 + 0.5, alpha[..., None]], -1)
    orm = np.stack([occlusion, np.full_like(alpha, kind.roughness), np.zeros_like(alpha), alpha], -1)
    return Picture(color_out.astype(np.float32), normal_out.astype(np.float32), orm.astype(np.float32))
