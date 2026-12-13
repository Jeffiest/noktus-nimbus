"""Wise Owl Forest's own pictures painted anew for the High Detail Meshes pack (docs/VEGETATION.md, "The forest's bark"): its trees' bark and
the atlas beside it, each a replacement for the game's picture at four times its detail, laid out as the game's is (where its moss lies,
the atlas's parts), its moss and its colours set down as numbers measured from the game's, the painting our own."""

from __future__ import annotations

import math
from dataclasses import dataclass, field

import numpy as np

from .colour import linear_to_srgb, srgb_to_linear
from .paint import Picture, _value_noise, normal_from_height, painterly
from .props import Wood, paint_log_end, paint_log_sides


@dataclass
class Moss:
    """Where moss grows on a picture, in its uvs (v down it): a band across rows a0 to a1, densest at peak and dripping thinner below it
    ('band'); or a strip down columns a0 to a1 over rows v0 to v1 ('strip'). Density 0 to 1: how much of it the moss covers where densest."""
    kind: str
    a0: float
    a1: float
    peak: float = 0.0
    v0: float = 0.0
    v1: float = 1.0
    density: float = 0.5


@dataclass
class ForestBark:
    """The forest's great trunks' bark, tiling both ways: deep, near-black fissures up it between rough ridges flecked with pale lichen,
    long cracks where the game's have them; fine-grained moss where Moss says."""
    light: tuple[int, int, int] = (160, 146, 122)  # the ridges' grey-beige
    dark: tuple[int, int, int] = (8, 6, 4)         # the fissures' near black
    moss: tuple[int, int, int] = (110, 124, 26)    # yellow-olive, stippled bright and dark
    strips: int = 16                               # ridges round it, a whole number so it tiles
    mosses: tuple[Moss, ...] = ()
    cracks: tuple[tuple[float, float, float], ...] = ()  # long dark cracks: (u, v0, v1)
    roughness: float = 0.88


def _noise(rng: np.random.Generator, size: int, cells: int) -> np.ndarray:
    return _value_noise(rng, size, cells)


def _stretched(rng: np.random.Generator, size: int, across: int, up: int) -> np.ndarray:
    """A smooth noise over size by size, 0 to 1, tiling both ways: across cells round it and up cells along it, so its features run long up
    the picture (bark's grain)."""
    lattice = rng.random((up, across))
    fy = np.arange(size) * up / size
    fx = np.arange(size) * across / size
    y0 = np.floor(fy).astype(int) % up
    x0 = np.floor(fx).astype(int) % across
    ty = fy - np.floor(fy)
    tx = fx - np.floor(fx)
    ty = (ty * ty * (3 - 2 * ty))[:, None]
    tx = (tx * tx * (3 - 2 * tx))[None, :]
    a = lattice[y0][:, x0]
    b = lattice[y0][:, (x0 + 1) % across]
    c = lattice[(y0 + 1) % up][:, x0]
    d = lattice[(y0 + 1) % up][:, (x0 + 1) % across]
    return (a * (1 - tx) + b * tx) * (1 - ty) + (c * (1 - tx) + d * tx) * ty


def _ridged(n: np.ndarray) -> np.ndarray:
    return 1.0 - np.abs(n * 2.0 - 1.0)


def _cells(rng: np.random.Generator, size: int, across: int, up: int, warp_x: np.ndarray, warp_y: np.ndarray):
    """Cells over size by size, across by up of them, tiling both ways, the place looked up moved by warp (in cells): each texel's distance
    to its nearest cell's point and to the next (in cells, a cell's height counted as near its width, so each cell's features are drawn
    out up the picture as its cells are), and the nearest cell's own number, 0 to 1."""
    points = rng.random((up, across, 2))
    shade = rng.random((up, across))
    ys, xs = np.mgrid[0:size, 0:size].astype(np.float32)
    cx = xs / size * across + warp_x * 1.0
    cy = ys / size * up + warp_y * 1.0
    ix, iy = np.floor(cx).astype(int), np.floor(cy).astype(int)
    stretch = (size / up) / (size / across)  # a cell's height in its widths: distances up it counted that much shorter
    first = np.full(cx.shape, 99.0, np.float32)
    second = np.full(cx.shape, 99.0, np.float32)
    own = np.zeros(cx.shape, np.float32)
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            jx, jy = ix + dx, iy + dy
            wx, wy = jx % across, jy % up
            d = np.hypot(cx - (jx + points[wy, wx, 0]), (cy - (jy + points[wy, wx, 1])) * stretch / 5.0)
            nearer = d < first
            second = np.where(nearer, first, np.minimum(second, d))
            own = np.where(nearer, shade[wy, wx], own)
            first = np.where(nearer, d, first)
    return first, second, own


def moss_cover(kind: ForestBark, size: int, rng: np.random.Generator) -> np.ndarray:
    """How much moss covers each texel, 0 to 1: Moss's shapes, their edges wandering, running down in drips below a band, stippled as the
    game's fine moss is."""
    ys, xs = np.mgrid[0:size, 0:size].astype(np.float32) / size
    edge = _noise(rng, size, 20) - 0.5
    drips = _stretched(rng, size, 48, 3)
    stipple = _noise(rng, size, 320)
    clumps = _noise(rng, size, 36)
    cover = np.zeros((size, size), np.float32)
    for moss in kind.mosses:
        if moss.kind == 'band':
            rise = np.clip((ys - moss.a0) / max(moss.peak - moss.a0, 1e-3) + edge * 0.5, 0, 1)
            # Below its peak thinning to its foot, some drips running on further down.
            reach = moss.a1 + (drips - 0.5) * 0.35
            fall = np.clip((reach - ys) / max(moss.a1 - moss.peak, 1e-3), 0, 1) ** 1.5
            shape = np.where(ys < moss.peak, rise, fall)
        else:
            across = np.clip(np.minimum(xs - moss.a0, moss.a1 - xs) / 0.04 + edge * 1.5, 0, 1)
            along = np.clip(np.minimum(ys - moss.v0, moss.v1 - ys) / 0.04 + edge, 0, 1)
            shape = across * along
        cover = np.maximum(cover, shape * moss.density * (0.6 + 0.8 * clumps))
    # Stippled: as dense as its cover where it's densest, each texel a speck of moss or of the bark under it.
    return np.clip((cover - (1.0 - stipple) * 0.55) * 2.2, 0, 1)


def forest_bark_layers(seed: int, kind: ForestBark, size: int) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """The bark's colour (linear light), relief (0 to 1) and occlusion, size a side, tiling both ways but for where its moss lies: ridges
    of ridged noise drawn out up it, the deep fissures between them near black, the ridges rough and flecked with pale lichen."""
    rng = np.random.default_rng(seed)
    # The fissures: the edges of long cells, kind.strips round it and a fifth as many up it, warped so they wander and interlace.
    warp_x = (_stretched(rng, size, 6, 3) - 0.5) * 0.6 + (_stretched(rng, size, 20, 6) - 0.5) * 0.25
    warp_y = (_noise(rng, size, 8) - 0.5) * 0.5
    first, second, own = _cells(rng, size, kind.strips, max(2, kind.strips // 5), warp_x, warp_y)
    gap = second - first
    fine_cells = _cells(rng, size, kind.strips * 3, max(3, kind.strips * 3 // 6), warp_x * 2.0, warp_y * 2.0)
    fine_gap = fine_cells[1] - fine_cells[0]
    crust = _noise(rng, size, 200)
    mottle = _noise(rng, size, 30)
    tint = _noise(rng, size, 12)
    fibres = _stretched(rng, size, kind.strips * 12, 6)  # streaks up each plate, its grain
    # The fissures' edges ragged: the gap roughened before it's taken as fissure or plate.
    gap = gap + (crust - 0.5) * 0.08 + (fibres - 0.5) * 0.06
    # Each plate domed up from its fissures, its own height, scored by finer cracks, streaked and rough with crust.
    relief = np.clip(gap / 0.35, 0, 1) ** 0.6 * (0.75 + 0.25 * own) - 0.3 * (1.0 - np.clip(fine_gap / 0.1, 0, 1)) + 0.15 * crust + 0.2 * fibres
    relief = (relief - relief.min()) / (relief.max() - relief.min())
    ys, xs = np.mgrid[0:size, 0:size].astype(np.float32) / size
    long_cracks = np.zeros_like(xs)
    for u, v0, v1 in kind.cracks:
        wander = (_stretched(rng, size, 4, 6) - 0.5) * 0.01
        line = np.abs(xs - u - wander) < 0.004
        long_cracks = np.maximum(long_cracks, line * (ys > v0) * (ys < v1))
    fissure = np.maximum(1.0 - np.clip(gap / (0.1 + 0.1 * crust), 0, 1) ** 0.8, long_cracks)
    flecks = np.clip((crust - 0.72) * 5.0, 0, 1) * np.clip((relief - 0.5) * 3.0, 0, 1)
    tone = np.clip(0.15 + 0.4 * own + 0.45 * relief + 0.25 * (mottle - 0.5) + 0.35 * (crust - 0.5) + 0.5 * (fibres - 0.5), 0, 1) ** 1.5
    tone = tone * (1.0 - 0.95 * fissure) + 0.35 * flecks
    light = srgb_to_linear(np.array(kind.light) / 255.0)
    dark = srgb_to_linear(np.array(kind.dark) / 255.0)
    colour = dark + (light - dark) * np.clip(tone, 0, 1)[..., None]
    # Here and there a greyer, here and there a redder brown.
    colour = colour * (1.0 + 0.25 * (tint - 0.5)[..., None] * np.array([1.0, 0.6, -0.4]))
    lichen = srgb_to_linear(np.array([150, 150, 120]) / 255.0)
    colour = colour + (lichen - colour) * (flecks * 0.6)[..., None]
    relief = relief - 0.5 * long_cracks
    cover = moss_cover(kind, size, rng)
    moss = srgb_to_linear(np.array(kind.moss) / 255.0)
    speck = _noise(rng, size, 260)
    moss_colour = moss * (0.35 + 1.4 * speck ** 1.5)[..., None]
    colour = colour + (moss_colour - colour) * cover[..., None]
    relief = relief * (1 - 0.5 * cover) + cover * (0.55 + 0.3 * speck)
    occlusion = np.clip(0.4 + 0.6 * (1.0 - fissure), 0, 1)
    occlusion = np.maximum(occlusion, cover * 0.9)
    return colour, relief, occlusion


def _picture(colour: np.ndarray, relief: np.ndarray, occlusion: np.ndarray, roughness: float, seed: int, strength: float) -> Picture:
    alpha = np.ones(relief.shape, np.float32)
    normal = normal_from_height(relief, alpha, strength=strength)
    colour = painterly(colour, seed, 0.35, tiling=True)
    color_out = np.concatenate([linear_to_srgb(np.clip(colour, 0, 1)), alpha[..., None]], -1)
    normal_out = np.concatenate([normal * 0.5 + 0.5, alpha[..., None]], -1)
    orm = np.stack([occlusion, np.full_like(alpha, roughness), np.zeros_like(alpha), alpha], -1)
    return Picture(color_out, normal_out, orm)


def paint_forest_bark(seed: int, kind: ForestBark, size: int = 1024) -> Picture:
    """The forest's trunks' bark (ForestBark), size a side."""
    colour, relief, occlusion = forest_bark_layers(seed, kind, size)
    return _picture(colour, relief, occlusion, kind.roughness, seed, size / 28.0)


@dataclass
class ForestAtlas:
    """The atlas beside the forest's bark (the game's d02b09): weathered planks across its top-left quarter's upper half, a log's cut end
    and a rough patch of bark below them, a strip of thick moss down bark across its lower left, and its right half bark with a thinner
    strip of moss and two long cracks."""
    planks: Wood = field(default_factory=lambda: Wood(light=(92, 84, 66), dark=(26, 23, 17)))
    end: Wood = field(default_factory=lambda: Wood(light=(150, 128, 92), dark=(40, 30, 20)))
    left: ForestBark = field(default_factory=lambda: ForestBark(mosses=(Moss('strip', 0.25, 0.75, density=0.85),)))
    patch: ForestBark = field(default_factory=lambda: ForestBark(strips=8))
    # Painted a side the atlas's size, its left half set in the atlas's right half: its moss and cracks where they lie there (u 0.625 to
    # 0.875, cracks at 0.69 and 0.78), less the half it's moved by.
    right: ForestBark = field(default_factory=lambda: ForestBark(mosses=(Moss('strip', 0.125, 0.375, v0=0.0, v1=1.0, density=0.45),),
                                                               cracks=((0.19, 0.2, 0.85), (0.28, 0.25, 0.9))))
    roughness: float = 0.88


def paint_forest_atlas(seed: int, kind: ForestAtlas, size: int = 1024) -> Picture:
    """The atlas (ForestAtlas), size a side, each part painted at its own size and set in its place."""
    half, quarter = size // 2, size // 4
    colour = np.zeros((size, size, 3), np.float32)
    relief = np.zeros((size, size), np.float32)
    occlusion = np.ones((size, size), np.float32)

    def place(pic_colour, pic_relief, pic_occlusion, y, x):
        h, w = pic_relief.shape
        colour[y:y + h, x:x + w] = pic_colour
        relief[y:y + h, x:x + w] = pic_relief
        occlusion[y:y + h, x:x + w] = pic_occlusion

    def from_picture(picture: Picture, height: int, width: int, turn: bool = False):
        rgb = srgb_to_linear(picture.color[..., :3])
        occ = picture.orm[..., 0]
        # Its relief back from its normal map's slopes is more than it needs: its colour's lightness stands in for it.
        rel = (picture.color[..., :3].mean(-1))
        if turn:
            rgb, occ, rel = np.rot90(rgb), np.rot90(occ), np.rot90(rel)
        ys = (np.arange(height) * rgb.shape[0] / height).astype(int)
        xs = (np.arange(width) * rgb.shape[1] / width).astype(int)
        return rgb[ys][:, xs], rel[ys][:, xs], occ[ys][:, xs]

    # Two planks across, each a log's side turned on its side, a dark seam between them.
    plank = from_picture(paint_log_sides(seed + 1, kind.planks, half), quarter // 2, half, turn=True)
    for k in range(2):
        c, r, o = (a.copy() for a in plank)
        c[:3] *= 0.3
        r[:3] *= 0.3
        place(c, r, o, k * (quarter // 2), 0)
    place(*from_picture(paint_log_end(seed + 2, kind.end, quarter), quarter, quarter), quarter, 0)
    place(*forest_bark_layers(seed + 3, kind.patch, quarter), quarter, quarter)
    place(*forest_bark_layers(seed + 4, kind.left, half), half, 0)
    right = forest_bark_layers(seed + 5, kind.right, size)
    place(right[0][:, :half], right[1][:, :half], right[2][:, :half], 0, half)
    return _picture(colour, relief, occlusion, kind.roughness, seed, size / 28.0)


@dataclass
class ForestStone:
    """Wise Owl Forest's rocks' stone, our own material (its own uvs on the finer rocks, no atlas of the game's): lumpy, grainy blue-grey
    rock, pale lichen on its high patches, dark moss stippled over much of it as the game's mossy stones are; tiling both ways."""
    light: tuple[int, int, int] = (176, 188, 194)  # the stone's pale blue-grey
    dark: tuple[int, int, int] = (8, 10, 12)       # its hollows
    moss: tuple[int, int, int] = (70, 100, 62)     # the moss's dark green
    moss_share: float = 0.55                       # how much of it the moss covers
    roughness: float = 0.82


def paint_forest_stone(seed: int, kind: ForestStone, size: int = 1024) -> Picture:
    """The forest's stone (ForestStone), size a side: lumpy, grainy rock, pale lichen whitening its high patches, moss stippled over much
    of it, darkest in its hollows."""
    rng = np.random.default_rng(seed)
    octaves = [_noise(rng, size, cells) for cells in (4, 9, 20, 45, 110, 260)]
    lumps = 0.35 * octaves[0] + 0.25 * octaves[1] + 0.18 * octaves[2] + 0.12 * octaves[3] + 0.06 * octaves[4] + 0.04 * octaves[5]
    ridges = _ridged(_noise(rng, size, 14)) * 0.5 + _ridged(_noise(rng, size, 34)) * 0.5
    relief = 0.75 * lumps + 0.25 * ridges
    relief = (relief - relief.min()) / (relief.max() - relief.min())
    grain = octaves[5]
    hollow = np.clip((0.45 - relief) / 0.3, 0, 1)
    tone = np.clip(0.1 + 0.9 * relief + 0.35 * (grain - 0.5) + 0.2 * (octaves[4] - 0.5), 0, 1) ** 1.6 * (1.0 - 0.6 * hollow)
    light = srgb_to_linear(np.array(kind.light) / 255.0)
    dark = srgb_to_linear(np.array(kind.dark) / 255.0)
    colour = dark + (light - dark) * tone[..., None]
    # Pale lichen whitening the stone's high patches, grainy.
    lichen = np.clip((_noise(rng, size, 6) - 0.55) * 4.0, 0, 1) * np.clip((relief - 0.4) * 3.0, 0, 1) * (0.5 + 0.5 * grain)
    colour = colour + (srgb_to_linear(np.array([190, 198, 180]) / 255.0) - colour) * (lichen * 0.7)[..., None]
    # Moss stippled over much of it, thickest in its hollows and its patches.
    patches = np.clip((_noise(rng, size, 5) * 0.6 + hollow * 0.6 + octaves[2] * 0.2 - (1.0 - kind.moss_share)) * 2.5, 0, 1)
    stipple = _noise(rng, size, 300)
    cover = np.clip((patches - (1.0 - stipple) * 0.6) * 2.2, 0, 1)
    moss = srgb_to_linear(np.array(kind.moss) / 255.0)
    colour = colour + (moss * (0.4 + 1.1 * _noise(rng, size, 220))[..., None] - colour) * cover[..., None]
    relief = relief * (1 - 0.35 * cover) + cover * (0.5 + 0.2 * stipple) * 0.35
    occlusion = np.clip(0.5 + 0.5 * (1.0 - hollow), 0, 1)
    return _picture(colour, relief, occlusion, kind.roughness, seed, size / 24.0)
