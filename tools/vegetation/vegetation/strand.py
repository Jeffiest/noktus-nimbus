"""Strands and ivy, each a higher-resolution version of the game's own card it stands in for: a length of a garland, a leafy vine or a
twisted vine, laid along each of the game's strand cards end to end so a chain of them reads as one strand, and a patch of ivy lying on a
trunk. Leaves and wisps are folded strips as the palms' are (palm._strip), their pictures painted by palm.paint_broad_leaf and paint_blade
or here (a moss tress's, ivy's leaves)."""

from __future__ import annotations

import math
from dataclasses import dataclass

import numpy as np

from .colour import linear_to_srgb, srgb_to_linear
from .mesh import Mesh
from .paint import THIN, VEINED, WOODY, Picture, _blur, _downsample, normal_from_height, painterly
from .palm import _cells, _strip


def _tube(mesh: Mesh, centre, radius: float, rings: int, sides: int) -> None:
    """A tube along centre(t) (t 0 to 1), its uvs round it once and along it as many times as its length is round it (a whole number, so a
    strand's lengths join): its bark keeps its proportions, its ridges and cracks as fine along it as round it."""
    repeats = max(1, round(1.0 / (2.0 * math.pi * radius)))
    rows = []
    for r in range(rings + 1):
        t = r / rings
        c = np.asarray(centre(t), np.float32)
        ahead = np.asarray(centre(min(t + 1e-3, 1.0)), np.float32) - np.asarray(centre(max(t - 1e-3, 0.0)), np.float32)
        ahead /= max(float(np.linalg.norm(ahead)), 1e-6)
        side = np.cross(ahead, np.array([0.0, 0.0, 1.0]))
        if np.linalg.norm(side) < 1e-3:
            side = np.cross(ahead, np.array([1.0, 0.0, 0.0]))
        side /= np.linalg.norm(side)
        other = np.cross(ahead, side)
        row = []
        for k in range(sides + 1):
            a = 2.0 * math.pi * k / sides
            n = side * math.cos(a) + other * math.sin(a)
            row.append(mesh.add(c + n * radius, n, (k / sides, t * repeats), (t, 0.0), 1.0))
        rows.append(row)
    for r in range(rings):
        for k in range(sides):
            a, b, c, d = rows[r][k], rows[r][k + 1], rows[r + 1][k], rows[r + 1][k + 1]
            mesh.triangle(a, c, b)
            mesh.triangle(b, c, d)


@dataclass
class IvyPatch:
    """A patch of ivy lying on a surface as the game's do: the unit square x -0.5 to 0.5, y 0 to 1, many small leaves overlapping, their tips
    hanging (-y, down the world), facing +z out of it a little above it, on a stem wandering through it. Each leaf one of the picture's
    variants (paint_ivy_leaves), folded a little along its midrib with its edges curving back to the surface, as ivy's leaves are, and
    tinted a little its own way (COLOR_0: some yellower, some bluer)."""

    leaves: int = 26
    leaf_length: tuple[float, float] = (0.13, 0.22)
    lift: float = 0.02                        # how far off the surface the leaves stand
    stem_radius: float = 0.01
    shade: tuple[float, float] = (0.65, 1.0)
    curve: float = 0.22                       # how far its edges curve back towards the surface, of its half width
    variants: int = 2                         # the picture's leaves each way (paint_ivy_leaves)


def ivy_patch(seed: int, kind: IvyPatch) -> tuple[Mesh, Mesh, dict]:
    """An ivy patch: its leaves' mesh, its stem's mesh, and notes."""
    rng = np.random.default_rng(seed)
    shades = np.random.default_rng(seed + 1000)
    leaves, stems = Mesh(), Mesh()
    sway = rng.uniform(0.0, 2.0 * math.pi)
    _tube(stems, lambda t: (0.2 * math.sin(3.0 * t + sway), t, kind.stem_radius), kind.stem_radius, 8, 4)
    cell = 1.0 / kind.variants
    for i in range(kind.leaves):
        t = (i + rng.uniform(0.1, 0.9)) / kind.leaves
        x = 0.2 * math.sin(3.0 * t + sway) + rng.uniform(-0.32, 0.32)
        size = rng.uniform(*kind.leaf_length)
        turn = rng.uniform(-0.9, 0.9)
        tip_way = np.array([math.sin(turn), -math.cos(turn), 0.0])      # hanging, its tip down
        side = np.array([math.cos(turn), math.sin(turn), 0.0])
        tilt = rng.uniform(0.15, 0.45)                                  # its tip a little further off the surface
        base = np.array([x, t + 0.5 * size, kind.lift + 0.01 * (i % 3)])
        tip = base + tip_way * size + np.array([0.0, 0.0, tilt * size])
        half = 0.5 * size
        shade = float(shades.uniform(*kind.shade))
        tint = (shade * float(shades.uniform(0.9, 1.1)), shade, shade * float(shades.uniform(0.86, 1.08)))
        face = np.cross(tip - base, side)
        face /= max(float(np.linalg.norm(face)), 1e-6)
        if face[2] < 0:
            face = -face
        back = face * kind.curve * half * float(rng.uniform(0.6, 1.4))
        # Raised by as much as its edges curve back, so they never dip into the surface it lies on.
        base = base + np.array([0.0, 0.0, max(float(back[2]), 0.0)])
        tip = tip + np.array([0.0, 0.0, max(float(back[2]), 0.0)])
        # Its two halves either side of the midrib, the edges curved back: each half's normal leans out over its edge.
        left = face * 0.9 + side * 0.4
        right = face * 0.9 - side * 0.4
        left /= np.linalg.norm(left)
        right /= np.linalg.norm(right)
        row, col = (int(v) for v in divmod(int(rng.integers(kind.variants * kind.variants)), kind.variants))
        def uv(u: float, v: float) -> tuple[float, float]:
            # A hair inside its cell, so no corner lies on a cell's edge, where the sway couldn't tell which cell it's of.
            return ((col + 0.01 + 0.98 * u) * cell, (row + 0.01 + 0.98 * v) * cell)
        # u grows against side here, as the tip hangs down: the picture unmirrored, wound counter-clockwise from +z.
        corners = [(base + side * half - back, left, uv(0.0, 1.0)), (base, face, uv(0.5, 1.0)), (base - side * half - back, right, uv(1.0, 1.0)),
                   (tip + side * half - back, left, uv(0.0, 0.0)), (tip, face, uv(0.5, 0.0)), (tip - side * half - back, right, uv(1.0, 0.0))]
        b0, b1, b2, t0, t1, t2 = (leaves.add(p, n, u, (0.2, 0.5), 1.0, tint) for p, n, u in corners)
        leaves.triangle(b0, b1, t1)
        leaves.triangle(b0, t1, t0)
        leaves.triangle(b1, b2, t2)
        leaves.triangle(b1, t2, t1)
    return leaves, stems, {'triangles': leaves.triangles + stems.triangles}


@dataclass
class IvyLeaf:
    """An ivy leaf's picture: a long pointed middle lobe and shorter ones either side, a heart's notch at its stalk, its margin a little
    wavy; pale main veins out to each lobe with side veins off them and a net of fine ones between, each small cell of it a little domed, as
    ivy's are; lighter about its heart, darker at its rim, blotched; its sheen broken up by the veins and the blotches."""

    light: tuple[int, int, int] = (70, 104, 56)
    dark: tuple[int, int, int] = (14, 30, 14)
    vein: tuple[int, int, int] = (110, 136, 86)
    rim: float = 0.25             # how much darker at its rim
    roughness: float = 0.55


# Ivy's leaves vary: its lobes (angle, reach) and how wide each lobe is, how full the valleys between them, a hue (red, blue) on its colour.
IVY_VARIANTS = (
    {'lobes': ((0.0, 0.46), (0.82, 0.34), (-0.82, 0.34), (1.7, 0.24), (-1.7, 0.24)), 'lobe_width': 0.62, 'valley': 0.2, 'hue': (1.0, 1.0)},
    {'lobes': ((0.0, 0.44), (1.0, 0.33), (-1.0, 0.33), (1.8, 0.24), (-1.8, 0.24)), 'lobe_width': 0.8, 'valley': 0.27, 'hue': (1.08, 0.84)},
    {'lobes': ((0.0, 0.47), (0.95, 0.3), (-0.95, 0.3), (1.75, 0.26), (-1.75, 0.26)), 'lobe_width': 1.0, 'valley': 0.3, 'hue': (0.92, 1.06)},
    {'lobes': ((0.0, 0.42), (1.15, 0.37), (-1.15, 0.37), (1.95, 0.22), (-1.95, 0.22)), 'lobe_width': 0.55, 'valley': 0.18, 'hue': (0.97, 0.94)},
)


def _ivy_leaf(rng: np.random.Generator, kind: IvyLeaf, variant: dict, big: int) -> tuple[np.ndarray, ...]:
    """One leaf at big pixels a side: its colour (linear), alpha, height, occlusion and roughness."""
    ys, xs = np.mgrid[0:big, 0:big].astype(np.float32)
    cx, cy = 0.5 * big, 0.62 * big                    # where its veins meet
    dx, dy = xs - cx, cy - ys
    r = np.hypot(dx, dy) / big
    angle = np.arctan2(dx, dy)                        # 0 straight up, +-pi/2 to the sides
    lobes = variant['lobes']
    reach = np.full_like(angle, variant['valley'])
    for a, length in lobes:
        point = np.clip(1.0 - np.abs(angle - a) / variant['lobe_width'], 0.0, 1.0) ** 1.5
        reach = np.maximum(reach, variant['valley'] + (length - variant['valley']) * point)
    notch = np.clip(1.0 - (math.pi - np.abs(angle)) / 0.5, 0.0, 1.0)
    reach = reach * (1.0 - 0.7 * notch)
    wave = sum(math.sqrt(1.0 / k) * np.sin(k * angle + rng.uniform(0.0, 2.0 * math.pi)) for k in (7, 11, 17, 23))
    reach = reach * (1.0 + 0.012 * wave)
    alpha = np.clip((reach - r) * big * 0.5 + 0.5, 0.0, 1.0)
    stalk = np.clip(0.012 * big - np.abs(dx) + 0.5, 0.0, 1.0) * (ys > cy) * (ys < 0.98 * big)
    alpha = np.maximum(alpha, stalk)
    inside = np.clip(r / np.maximum(reach, 1e-3), 0.0, 1.0)
    # Main veins: from its heart out to each lobe's tip, bowing a little; side veins off each towards the margin, both sides, shorter
    # further out.
    main = np.zeros_like(r)
    side = np.zeros_like(r)
    for a, length in lobes:
        bow = rng.uniform(-0.15, 0.15)
        along = dx * math.sin(a) + dy * math.cos(a)
        off = -dx * math.cos(a) + dy * math.sin(a) - bow * along ** 2 / (length * big)
        main = np.maximum(main, np.clip(1.0 - np.abs(off) / (0.004 * big + 0.008 * np.maximum(along, 0.0)), 0.0, 1.0) * (along > 0)
                          * (along < length * big))
        for k in range(1, 5):
            at = (k / 5.0 + rng.uniform(-0.04, 0.04)) * length * big
            for way in (-1.0, 1.0):
                turn = way * rng.uniform(0.7, 1.0)
                run = (0.32 - 0.05 * k) * length * big
                ex, ey = math.sin(a + turn), math.cos(a + turn)
                # On the main vein where it has bowed to by then.
                shift = bow * at * at / (length * big)
                sx, sy = at * math.sin(a) - shift * math.cos(a), at * math.cos(a) + shift * math.sin(a)
                q = np.clip(((dx - sx) * ex + (dy - sy) * ey) / run, 0.0, 1.0)
                d = np.hypot(dx - (sx + q * run * ex), dy - (sy + q * run * ey))
                side = np.maximum(side, np.clip(1.0 - d / (0.0035 * big * (1.0 - 0.6 * q)), 0.0, 1.0) * (1.0 - q))
    coarse_edge, _ = _cells(big, big, big / 9.0, rng)
    fine_edge, _ = _cells(big, big, big / 26.0, rng)
    leafy = (inside < 0.94) * (alpha > 0.5)
    net = np.clip(1.0 - coarse_edge / (0.004 * big), 0.0, 1.0) * leafy
    areole = np.clip(1.0 - fine_edge / (0.0025 * big), 0.0, 1.0) * leafy
    dome = np.clip(fine_edge / (0.012 * big), 0.0, 1.0) * leafy
    main *= alpha
    side *= leafy
    veins = np.maximum(main, np.maximum(0.8 * side, np.maximum(0.55 * net, 0.3 * areole)))
    # Colour: lighter about its heart, darker at its rim, blotched broad and fine; veins pale, each cell lighter in its middle.
    def field(radius: float) -> np.ndarray:
        noise = _blur(rng.random((big, big)).astype(np.float32), max(1, int(radius)))
        return (noise - noise.mean()) / max(float(noise.std()), 1e-6)
    broad, fine = field(big / 8), field(big / 48)
    hue = np.array([variant['hue'][0], 1.0, variant['hue'][1]], np.float32)
    light = srgb_to_linear(np.array(kind.light) / 255.0) * hue
    dark = srgb_to_linear(np.array(kind.dark) / 255.0) * hue
    vein = srgb_to_linear(np.array(kind.vein) / 255.0)
    tone = np.clip(0.62 - 0.22 * inside + 0.12 * broad + 0.05 * fine - kind.rim * np.clip((inside - 0.84) * 6.0, 0.0, 1.0), 0.0, 1.0)
    colour = dark + (light - dark) * tone[..., None]
    colour = colour * (1.0 + 0.08 * dome[..., None])
    colour = colour + (vein - colour) * (0.6 * veins)[..., None]
    height = (1.0 - inside ** 2) * 0.35 - 0.2 * main - 0.12 * side - 0.07 * net - 0.04 * areole + 0.05 * dome + 0.015 * fine
    occlusion = np.clip(0.78 + 0.2 * inside - 0.1 * main - 0.06 * net + 0.04 * dome, 0.0, 1.0)
    roughness = np.clip(kind.roughness + 0.1 * broad * 0.5 + 0.12 * veins - 0.08 * dome, 0.25, 1.0)
    thickness = np.clip(THIN + (VEINED - THIN) * np.maximum(main, 0.6 * side) + 0.1 * net + (WOODY - THIN) * stalk * (inside >= 0.999), 0, 1) * alpha
    return colour, alpha, height, occlusion, roughness, thickness


def paint_ivy_leaves(seed: int, kind: IvyLeaf, size: int = 256, supersample: int = 2) -> Picture:
    """Four ivy leaves, each size pixels a side, two by two (IVY_VARIANTS, in order across then down); each its stalk at its bottom middle,
    its lobes over its upper half and sides."""
    rng = np.random.default_rng(seed)
    big = size * supersample
    parts = [_ivy_leaf(rng, kind, variant, big) for variant in IVY_VARIANTS]
    def tiled(i: int) -> np.ndarray:
        return np.concatenate([np.concatenate([parts[0][i], parts[1][i]], 1), np.concatenate([parts[2][i], parts[3][i]], 1)], 0)
    colour, alpha, height, occlusion, roughness, thickness = (tiled(i) for i in range(6))
    normal = normal_from_height(height * alpha, alpha, strength=big / 16.0)
    colour = painterly(_downsample(colour, supersample), seed)
    alpha = _downsample(alpha, supersample)
    normal = _downsample(normal, supersample)
    normal /= np.maximum(np.linalg.norm(normal, axis=-1, keepdims=True), 1e-6)
    occlusion = _downsample(occlusion, supersample)
    roughness = _downsample(roughness, supersample)
    thickness = _downsample(thickness, supersample)
    covered = alpha > 0.5
    mean = colour[covered].mean(axis=0) if covered.any() else np.zeros(3, np.float32)
    filled = np.where((alpha > 0.02)[..., None], colour, _blur(colour * alpha[..., None], 4) / np.maximum(_blur(alpha, 4), 1e-3)[..., None])
    filled = np.where((_blur(alpha, 4) < 1e-3)[..., None], mean, filled)
    color_out = np.concatenate([linear_to_srgb(np.clip(filled, 0, 1)), alpha[..., None]], -1)
    normal_out = np.concatenate([normal * 0.5 + 0.5, np.ones_like(alpha)[..., None]], -1)
    orm = np.stack([occlusion, roughness, thickness, np.ones_like(alpha)], -1)
    return Picture(color_out, normal_out, orm)


@dataclass
class HangingMoss:
    """A length of garland as the game's are: a thin stem with tresses of Spanish moss hanging from it (+x, straight down the world with the
    model's "hangs" marker), gathered in clumps, each tress two crossed strips so it holds from any side, swinging a little as it falls; and
    between them cushions of moss growing on the stem itself, short tufts standing out all round it, greener."""

    stem_radius: float = 0.0092
    wisps: int = 15
    clumps: int = 4
    tufts: int = 28                                      # the moss growing on it
    tuft_length: tuple[float, float] = (0.022, 0.05)    # of its length
    wisp_length: tuple[float, float] = (0.06, 0.32)    # of its length
    wisp_width: float = 0.5                             # of its own length: its picture's, so its texels stay square
    shade: tuple[float, float] = (0.7, 1.0)


def hanging_moss(seed: int, kind: HangingMoss) -> tuple[Mesh, Mesh, dict]:
    """A length of garland: its tresses' mesh and its stem's."""
    rng = np.random.default_rng(seed)
    shades = np.random.default_rng(seed + 1000)
    wisps, stems = Mesh(), Mesh()
    _tube(stems, lambda t: (0.0, t, 0.0), kind.stem_radius, 8, 4)        # rings enough to follow its chain's curve
    centres = np.sort(rng.uniform(0.05, 0.95, kind.clumps))
    for i in range(kind.wisps):
        # Most in clumps, longest at a clump's heart; a few short ones between.
        if rng.random() < 0.8:
            c = centres[rng.integers(len(centres))]
            t = float(np.clip(c + rng.normal(0.0, 0.035), 0.0, 1.0))
            near = 1.0 - min(abs(t - c) / 0.08, 1.0)
        else:
            t, near = float(rng.uniform(0.0, 1.0)), 0.0
        length = kind.wisp_length[0] + (kind.wisp_length[1] - kind.wisp_length[0]) * (0.25 + 0.75 * near) * rng.uniform(0.6, 1.0)
        # Falling straight down, swinging a little along the stem and out of it as it goes, as a hanging tress settles.
        lean, swing, phase = rng.uniform(-0.12, 0.12), rng.uniform(0.04, 0.1), rng.uniform(0.0, 2.0 * math.pi)
        base = np.array([0.0, t, 0.0])
        points = [base + length * np.array([f, lean * f + 0.5 * swing * math.sin(2.5 * f + phase) - 0.5 * swing * math.sin(phase),
                                            swing * (math.sin(3.0 * f + phase) - math.sin(phase))]) for f in (0.0, 0.5, 1.0)]
        widths = [kind.wisp_width * length] * len(points)
        shade = float(shades.uniform(*kind.shade))
        for up in (np.array([0.0, 0.0, 1.0]), np.array([0.0, 1.0, 0.0])):   # crossed: one face across the stem, one along it
            _strip(wisps, points, widths, 0.0, up, [0.3, 0.7, 1.0], [0.55, 0.85, 1.0], shade)
    # Moss on the stem: short tufts out all round it in little runs, as cushion moss grows along a vine, greener than the hanging moss.
    runs = rng.uniform(0.0, 1.0, max(1, kind.tufts // 4))
    for i in range(kind.tufts):
        t = float(np.clip(runs[i % len(runs)] + rng.normal(0.0, 0.04), 0.0, 1.0))
        around = rng.uniform(0.0, 2.0 * math.pi)
        out = np.array([math.cos(around), rng.uniform(-0.3, 0.3), math.sin(around)])
        out /= np.linalg.norm(out)
        length = rng.uniform(*kind.tuft_length)
        base = np.array([0.0, t, 0.0]) + out * kind.stem_radius * 0.5
        points = [base + out * length * f for f in (0.0, 1.0)]
        shade = float(shades.uniform(0.55, 0.85))
        tint = (0.85 * shade, shade, 0.75 * shade)
        side_hint = np.array([0.0, 1.0, 0.0])
        for up in (side_hint, np.cross(out, side_hint)):
            start = len(wisps.colours)
            _strip(wisps, points, [kind.wisp_width * length] * 2, 0.0, up, [0.6, 0.8], [0.5, 0.8], shade)
            wisps.colours[start:] = [np.asarray(tint, np.float32)] * (len(wisps.colours) - start)
    return wisps, stems, {'triangles': wisps.triangles + stems.triangles}


@dataclass
class MossTress:
    """A tress of Spanish moss's picture: many fine curly strands falling from its root (the bottom middle, as a strip's base is), kinked and
    branching, tangled thick and full near the root, hanging in locks that taper into single strands of all lengths below; the strands behind darker than those in
    front, a dark, cool moss green."""

    light: tuple[int, int, int] = (62, 82, 44)       # as dark as the game's own garland, cooler (the owner, 2026-12-09)
    dark: tuple[int, int, int] = (14, 22, 12)
    strands: int = 130
    locks: int = 4              # the bundles its strands hang in, gaps between them (kept as the picture shrinks, so it never turns solid)
    branching: float = 0.1      # the chance a step sprouts a side strand
    kink: float = 0.55          # how sharply a strand turns at each small step, radians: Spanish moss's strands curl tightly
    roughness: float = 0.85


def paint_moss_tress(seed: int, kind: MossTress, size: int = 256, supersample: int = 2) -> Picture:
    """A tress up the picture (its root at the bottom), twice as tall as wide."""
    rng = np.random.default_rng(seed)
    big = size * supersample
    h, w = big * 2, big
    ys, xs = np.mgrid[0:h, 0:w].astype(np.float32)
    colour = np.zeros((h, w, 3), np.float32)
    alpha = np.zeros((h, w), np.float32)
    light = srgb_to_linear(np.array(kind.light) / 255.0)
    dark = srgb_to_linear(np.array(kind.dark) / 255.0)
    step = 0.006 * h

    def segment(ax: float, ay: float, bx: float, by: float, thick: float, fibre: np.ndarray) -> None:
        margin = math.ceil(thick) + 1
        x0, x1 = int(max(min(ax, bx) - margin, 0)), int(min(max(ax, bx) + margin + 1, w))
        y0, y1 = int(max(min(ay, by) - margin, 0)), int(min(max(ay, by) + margin + 1, h))
        if x0 >= x1 or y0 >= y1:
            return
        sl = (slice(y0, y1), slice(x0, x1))
        dx, dy = bx - ax, by - ay
        q = np.clip(((xs[sl] - ax) * dx + (ys[sl] - ay) * dy) / max(dx * dx + dy * dy, 1e-6), 0.0, 1.0)
        d = np.hypot(xs[sl] - (ax + q * dx), ys[sl] - (ay + q * dy))
        on = np.clip(thick - d + 0.5, 0.0, 1.0)
        take = on > alpha[sl]
        colour[sl] = np.where(take[..., None], fibre, colour[sl])
        alpha[sl] = np.maximum(alpha[sl], on)

    def strand(x: float, y: float, heading: float, length: float, thick: float, tone: float, branch: bool, lock: tuple[float, float]) -> None:
        steps = max(3, int(length / step))
        drift = heading
        for k in range(steps):
            f = k / steps
            # Its way wanders slowly, settling back towards falling straight (up the picture) along its lock's line, kept off the picture's
            # sides; each small step kinks off it, tightly, so the strand curls as Spanish moss's do.
            line = lock[0] + lock[1] * (h - y)
            drift = 0.9 * drift + rng.normal(0.0, 0.05) - (0.1 + 0.45 * f) * (x - line) / w
            heading = drift + rng.normal(0.0, kind.kink)
            nx, ny = x + math.sin(heading) * step, y - math.cos(heading) * step
            if not (1.0 < nx < w - 1.0) or ny < 1.0:
                return
            fibre = dark + (light - dark) * float(np.clip(tone + 0.15 * f + rng.uniform(-0.05, 0.05), 0.0, 1.0))
            segment(x, y, nx, ny, thick * (1.0 - 0.45 * f), fibre)
            if branch and rng.random() < kind.branching:
                strand(nx, ny, drift + rng.choice((-1.0, 1.0)) * rng.uniform(0.4, 1.0), (1.0 - f) * length * rng.uniform(0.08, 0.3),
                       0.85 * thick, tone + 0.05, False, lock)
            x, y = nx, ny

    # Each lock: where it leaves the root (of the width, from the middle), how it leans as it falls, its longest strand (of the height).
    spread = np.linspace(-0.3, 0.3, kind.locks) + rng.uniform(-0.03, 0.03, kind.locks)
    locks = [(float(a), float(rng.uniform(-0.06, 0.06) + 0.15 * a), float(np.clip(1.05 - 0.9 * abs(a) + rng.uniform(-0.15, 0.05), 0.5, 1.0)))
             for a in spread]
    share = rng.uniform(0.5, 1.5, kind.locks)
    share /= share.sum()
    for n in range(kind.strands):
        # From the root, spreading; most long, a few short. Drawn back to front: the later lighter, as the front ones catch the light.
        # Full at its root, tapering below in locks: the longest from its middle, the outer ones shorter, each drawing in as it falls.
        at, lean, longest = locks[int(rng.choice(kind.locks, p=share))]
        root = at + rng.normal(0.0, 0.045)
        reach = rng.uniform(0.25, 1.0) ** 0.5 * longest
        tone = 0.2 + 0.6 * n / kind.strands + rng.uniform(-0.1, 0.1)
        strand((0.5 + root) * w, h * (0.99 - rng.uniform(0.0, 0.08)), rng.normal(0.0, 0.2), 0.96 * h * reach,
               0.6 * supersample, tone, True, ((0.5 + at) * w, lean))
    height = _blur(alpha, supersample) * 0.5
    normal = normal_from_height(height, alpha, strength=w / 40.0)
    crowd = _blur(alpha, max(1, w // 24))
    occlusion = np.clip(1.0 - 0.5 * crowd / max(float(crowd.max()), 1e-6) - 0.25 * (ys / h) ** 3, 0.0, 1.0)
    colour = painterly(_downsample(colour, supersample), seed)
    alpha = _downsample(alpha, supersample)
    normal = _downsample(normal, supersample)
    normal /= np.maximum(np.linalg.norm(normal, axis=-1, keepdims=True), 1e-6)
    occlusion = _downsample(occlusion, supersample)
    solid = alpha > 0.5
    mean = colour[solid].mean(axis=0) if solid.any() else np.zeros(3, np.float32)
    filled = np.where((alpha > 0.02)[..., None], colour, mean)
    color_out = np.concatenate([linear_to_srgb(np.clip(filled, 0, 1)), alpha[..., None]], -1)
    normal_out = np.concatenate([normal * 0.5 + 0.5, np.ones_like(alpha)[..., None]], -1)
    # Thin as a leaf (THIN): light comes through a tress between its fine strands as through a leaf, as the owner saw it lit (2026-12-09).
    orm = np.stack([occlusion, np.full_like(alpha, kind.roughness), np.full_like(alpha, THIN), np.ones_like(alpha)], -1)
    return Picture(color_out, normal_out, orm)


@dataclass
class Spray:
    """A length of leafy vine as the game's are: a stem zigzagging up y in the card's plane, ovate leaves alternating side to side along it,
    angled out and along (+y, the game's v, up the world), a little out of the plane."""

    leaves: int = 14
    leaf_length: tuple[float, float] = (0.17, 0.27)
    leaf_width: float = 0.5
    angle: float = 0.75                          # radians off straight out, along the stem
    stem_radius: float = 0.0138
    zigzag: float = 0.025
    shade: tuple[float, float] = (0.65, 1.0)


def spray(seed: int, kind: Spray) -> tuple[Mesh, Mesh, dict]:
    """A length of leafy vine: its leaves' mesh and its stem's."""
    rng = np.random.default_rng(seed)
    shades = np.random.default_rng(seed + 1000)
    leaves, stems = Mesh(), Mesh()

    def centre(t: float):
        return (kind.zigzag * math.sin(2.0 * math.pi * 3.0 * t) * math.sin(math.pi * t) ** 2, t, 0.0)

    _tube(stems, centre, kind.stem_radius, 12, 4)
    for i in range(kind.leaves):
        t = (i + rng.uniform(0.2, 0.8)) / kind.leaves
        side = 1.0 if i % 2 == 0 else -1.0
        a = kind.angle + rng.uniform(-0.45, 0.35)           # loosely, as a vine's leaves hang
        out = np.array([side * math.cos(a), math.sin(a), rng.uniform(-0.35, 0.35)])
        out /= np.linalg.norm(out)
        length = rng.uniform(*kind.leaf_length) * (0.85 + 0.3 * math.sin(math.pi * t))   # alike at both ends, so a chain doesn't pulse
        base = np.asarray(centre(t), np.float32)
        droop = np.array([0.0, -rng.uniform(0.1, 0.4), 0.0]) * length
        points = [base + out * length * f + droop * f * f for f in (0.0, 0.34, 0.67, 1.0)]
        widths = [kind.leaf_width * length * w for w in (0.6, 1.0, 0.95, 0.6)]
        _strip(leaves, points, widths, 0.2, np.array([0.0, 0.0, 1.0]), [0.3 + 0.7 * f for f in (0.0, 0.34, 0.67, 1.0)], [0.75, 0.85, 0.95, 1.0],
               float(shades.uniform(*kind.shade)))
    return leaves, stems, {'triangles': leaves.triangles + stems.triangles}


@dataclass
class TwistedVine:
    """A length of the game's twisted vine: two stems twisting loosely round each other up y, unevenly, crossing and parting, the pair
    wandering a little, a woody one and a thinner mossy one wound round it; now and then a burst of narrow spiky leaves springing from them,
    fanning up and down. Each stem ends where it began, at the same distance apart and the same way, so lengths join, each stem its own."""

    stems: int = 2
    turns: float = 1.0         # whole turns: each stem ends where it began, so the woody one runs on as itself
    gap: float = 0.022         # how far apart they twist, on average
    part: float = 0.6          # how much the gap opens and closes along a length
    wander: float = 0.025      # how far the pair strays from the card's middle line
    stem_radius: float = 0.0115
    mossy_radius: float = 0.0085   # the mossy stem's
    rosettes: int = 2
    rosette_leaves: tuple[int, int] = (12, 15)
    leaf_length: tuple[float, float] = (0.13, 0.24)
    leaf_width: float = 0.2   # of its length
    shade: tuple[float, float] = (0.65, 1.0)


def twisted_vine(seed: int, kind: TwistedVine) -> tuple[Mesh, list[Mesh], dict]:
    """A length of twisted vine: its leaves' mesh and its stems' (the woody one's, the mossy one's)."""
    rng = np.random.default_rng(seed)
    shades = np.random.default_rng(seed + 1000)
    leaves, woody, mossy = Mesh(), Mesh(), Mesh()
    # Each a whole number of waves over the length, so every length's ends are alike and a chain runs on without a step; the gap and the
    # wander level at the ends, so a card whose v runs the other way joins as smoothly.
    swirl = rng.uniform(0.0, 2.0 * math.pi)
    lean = rng.uniform(0.0, 2.0 * math.pi)

    def middle(t: float) -> np.ndarray:
        stray = kind.wander * math.sin(math.pi * t) ** 2
        return np.array([stray * math.cos(lean), t, stray * math.sin(lean)])

    def stem_at(t: float, phase: float) -> np.ndarray:
        turn = 2.0 * math.pi * kind.turns * (t + 0.06 * math.sin(2.0 * math.pi * t + swirl) - 0.06 * math.sin(swirl))
        gap = kind.gap * (1.0 - kind.part * math.cos(4.0 * math.pi * t))
        return middle(t) + gap * np.array([math.cos(phase + turn), 0.0, math.sin(phase + turn)])

    for s_, (mesh, radius) in enumerate(((woody, kind.stem_radius), (mossy, kind.mossy_radius))):
        phase = 2.0 * math.pi * s_ / kind.stems
        # Twelve rings, 30 degrees of the turn each: as smooth a twist as 16, within the standard's 400 triangles a card (2026-12-12).
        _tube(mesh, lambda t, phase=phase: stem_at(t, phase), radius, 12, 4)
    # Bursts at uneven heights, one in each half.
    heights = [rng.uniform(0.12 + 0.5 * r, 0.38 + 0.5 * r) for r in range(kind.rosettes)]
    for t in heights:
        heart = middle(t)
        count = int(rng.integers(kind.rosette_leaves[0], kind.rosette_leaves[1] + 1))
        for i in range(count):
            heading = 2.0 * math.pi * i / count + rng.uniform(-0.35, 0.35)
            rise = rng.uniform(-0.45, 0.95)             # out, most up the stem, some down
            way = np.array([math.cos(heading) * math.cos(rise), math.sin(rise), math.sin(heading) * math.cos(rise)])
            length = rng.uniform(*kind.leaf_length)
            points = [heart + way * length * f + np.array([0.0, -0.3 * length * f * f, 0.0]) for f in (0.0, 0.5, 1.0)]
            out = np.array([math.cos(heading), 0.0, math.sin(heading)])
            w = kind.leaf_width * length
            _strip(leaves, points, [w, 0.9 * w, 0.2 * w], 0.3, out, [0.3, 0.6, 1.0], [0.6, 0.8, 1.0], float(shades.uniform(*kind.shade)))
    return leaves, [woody, mossy], {'triangles': leaves.triangles + woody.triangles + mossy.triangles}


def _rotated(array: np.ndarray, degrees: float) -> np.ndarray:
    """Each of a picture's four channels turned anticlockwise, the box grown to hold it."""
    from PIL import Image
    return np.stack([np.asarray(Image.fromarray(np.ascontiguousarray(array[..., c]).astype(np.float32), 'F')
                                .rotate(degrees, resample=Image.BILINEAR, expand=True)) for c in range(4)], -1)


def ivy_clusters(leaves: Picture, seed: int, size: int = 1024, per_cell: tuple[int, int] = (16, 20), length: tuple[float, float] = (0.3, 0.4),
                 turn: float = 0.9, shade: tuple[float, float] = (0.65, 1.0), behind: float = 0.6,
                 vine_colour: tuple[float, float, float] = (0.06, 0.05, 0.03)) -> Picture:
    """A picture of 2 by 2 cells, each a vine down its middle and ivy leaves on it painted from paint_ivy_leaves' four (each tip up within `turn` of straight up,
    as the picture's leaves are, the card laying it upside down so they hang with their stalks at its firm edge; its length a share of the
    cell, tinted its own way as the patch's leaves were, those further back darker),
    laid over each other in straight alpha: a card of it shows a cluster of leaves for one card's overdraw (the owner's, 2026-12-12)."""
    from PIL import Image
    rng = np.random.default_rng(seed)
    step = size // 2
    src = leaves.color.shape[0] // 2

    def fit(array: np.ndarray, tall: int) -> np.ndarray:
        return np.stack([np.asarray(Image.fromarray(np.ascontiguousarray(array[..., c]).astype(np.float32), 'F').resize((tall, tall), Image.BILINEAR))
                         for c in range(4)], -1)

    color = np.zeros((size, size, 4), np.float32)
    normal = np.zeros((size, size, 4), np.float32)
    normal[...] = (0.5, 0.5, 1.0, 1.0)
    orm = np.zeros((size, size, 4), np.float32)
    orm[..., 0] = 1.0
    orm[..., 1] = 0.55
    orm[..., 3] = 1.0
    rects = []
    for row in range(2):
        for col in range(2):
            count = int(rng.integers(per_cell[0], per_cell[1] + 1))
            # A vine down the cell's middle, wandering a little, and every leaf's stalk on it, the leaves either side of it in turn, their
            # tips turned away from it (a leaf whose stalk ended in the air read as fallen, the owner's report of 2026-12-13). Laid on a
            # card upside down, the vine hangs down it with the leaves below their stalks.
            phase = float(rng.uniform(0.0, 2.0 * math.pi))
            vine_x = lambda fy, phase=phase: 0.5 + 0.045 * math.sin(6.0 * fy + phase)
            radius = 0.011 * step
            ys_, xs_ = np.mgrid[0:step, 0:step].astype(np.float32)
            reach = np.full((step, step), 1e9, np.float32)
            for fy in np.linspace(0.04, 0.96, 300):
                reach = np.minimum(reach, np.hypot(xs_ - vine_x(fy) * step, ys_ - fy * step))
            stem = np.clip(radius - reach + 0.5, 0.0, 1.0)
            cell = (slice(row * step, (row + 1) * step), slice(col * step, (col + 1) * step))
            stem_colour = np.array(vine_colour, np.float32) * (0.75 + 0.25 * np.clip(1.0 - reach / max(radius, 1.0), 0.0, 1.0))[..., None]
            color[cell][..., :3] = np.where(stem[..., None] > 0, stem_colour, color[cell][..., :3])
            color[cell][..., 3] = np.maximum(color[cell][..., 3], stem)
            orm[cell][..., 1] = np.where(stem > 0.5, 0.8, orm[cell][..., 1])
            for k in range(count):
                variant = int(rng.integers(4))
                vr, vc = divmod(variant, 2)
                box = (slice(vr * src, (vr + 1) * src), slice(vc * src, (vc + 1) * src))
                side = 1.0 if k % 2 == 0 else -1.0                              # its tip to the left (anticlockwise) or the right
                angle = math.degrees(side * rng.uniform(0.2, turn))
                tall = int(step * rng.uniform(*length))
                c = _rotated(fit(leaves.color[box], tall), angle)
                n = _rotated(fit(leaves.normal[box], tall), angle)
                o = _rotated(fit(leaves.orm[box], tall), angle)
                # The normal map's x and y turned with the picture (anticlockwise, x right and y up as glTF's are).
                phi = math.radians(angle)
                nx, ny = n[..., 0] * 2.0 - 1.0, n[..., 1] * 2.0 - 1.0
                n[..., 0] = (nx * math.cos(phi) - ny * math.sin(phi)) * 0.5 + 0.5
                n[..., 1] = (nx * math.sin(phi) + ny * math.cos(phi)) * 0.5 + 0.5
                h, w = c.shape[:2]
                # Its stalk's end (the leaf picture's bottom middle, 0.48 of it below its middle) turned with it, set on the vine.
                # Low enough on the vine that the most upright leaf (its tip about its length above its stalk) stays in the cell, the vine
                # running on bare above them: on the card, its tip trailing below its leaves.
                fy = 0.42 + 0.5 * (k + rng.uniform(0.0, 1.0)) / count
                base_x, base_y = col * step + vine_x(fy) * step, row * step + fy * step
                d = 0.48 * tall
                x = int(round(base_x - d * math.sin(phi) - w / 2))
                y = int(round(base_y - d * math.cos(phi) - h / 2))
                # Kept within its cell: cut where it runs over rather than moved off its vine.
                if x < col * step:
                    c, n, o = c[:, col * step - x:], n[:, col * step - x:], o[:, col * step - x:]
                    x = col * step
                if y < row * step:
                    c, n, o = c[row * step - y:], n[row * step - y:], o[row * step - y:]
                    y = row * step
                h, w = c.shape[:2]
                h, w = min(h, (row + 1) * step - y), min(w, (col + 1) * step - x)
                c, n, o = c[:h, :w], n[:h, :w], o[:h, :w]
                s = float(rng.uniform(*shade)) * (behind + (1.0 - behind) * k / max(count - 1, 1))
                tint = np.array([s * rng.uniform(0.9, 1.1), s, s * rng.uniform(0.86, 1.08)], np.float32)
                a = np.clip(c[..., 3:4], 0.0, 1.0)
                area = (slice(y, y + h), slice(x, x + w))
                under = color[area][..., 3:4]
                covered = a + under * (1.0 - a)
                color[area][..., :3] = (c[..., :3] * tint * a + color[area][..., :3] * under * (1.0 - a)) / np.maximum(covered, 1e-6)
                color[area][..., 3:4] = covered
                solid = a[..., 0] >= 0.5
                normal[area][solid] = n[solid]
                o = o.copy()
                o[..., 0] *= behind + (1.0 - behind) * k / max(count - 1, 1)
                orm[area][solid] = o[solid]
            # The whole cell: a card's base on its bottom edge, where the sway reads it.
            rects.append((col * step / size + 0.002, row * step / size + 0.002, (col + 1) * step / size - 0.002, (row + 1) * step / size - 0.002))
    alpha = color[..., 3:4]
    rgb = color[..., :3] * (alpha >= 0.5)
    weight = (alpha >= 0.5).astype(np.float32)

    def around(array: np.ndarray) -> np.ndarray:
        padded = np.pad(array, ((1, 1), (1, 1), (0, 0)), mode='edge')
        return sum(padded[1 + dy:1 + dy + size, 1 + dx:1 + dx + size] for dy in (-1, 0, 1) for dx in (-1, 0, 1))

    for _ in range(16):
        grown, count_ = around(rgb), around(weight)
        fill = (weight == 0.0) & (count_ > 0.0)
        rgb = np.where(fill, grown / np.maximum(count_, 1e-6), rgb)
        weight = np.where(fill, 1.0, weight)
    color[..., :3] = np.where(alpha >= 0.5, color[..., :3], rgb)
    return Picture(color, normal, orm, {'coverage': float(color[..., 3].mean()), 'cells': 2, 'rects': rects})


@dataclass
class IvyCards:
    """An ivy patch of a few cards of painted leaf clusters (ivy_clusters) rather than single leaves (the owner's, 2026-12-12: the patch of
    40 leaves cost 0.94 ms of Wise Owl Forest's floor at 1080p on an RTX 3070): `across` by `down` cards over the unit square, each a
    `grid` by `grid` of vertices so the "wraps" marker bends it round its trunk, domed a little off the surface; on the stem as before."""

    across: int = 2
    down: int = 2
    card_size: tuple[float, float] = (0.55, 0.7)
    jitter: float = 0.11
    shade: tuple[float, float] = (0.6, 0.8)  # each card's colour (COLOR_0), as dark as the single leaves were made
    lift: float = 0.025
    dome: float = 0.03
    grid: int = 3
    stem_radius: float = 0.01


def ivy_cards(seed: int, kind: IvyCards, cells: list[tuple[float, float, float, float]]) -> tuple[Mesh, Mesh, dict]:
    """An ivy patch of cluster cards: its leaves' mesh, its stem's mesh, and notes."""
    rng = np.random.default_rng(seed)
    leaves, stems = Mesh(), Mesh()
    sway = rng.uniform(0.0, 2.0 * math.pi)
    _tube(stems, lambda t: (0.2 * math.sin(3.0 * t + sway), t, kind.stem_radius), kind.stem_radius, 8, 4)
    g = kind.grid
    for r in range(kind.down):
        for q in range(kind.across):
            centre = np.array([(q + 0.5) / kind.across - 0.5 + rng.uniform(-kind.jitter, kind.jitter),
                               (r + 0.5) / kind.down + rng.uniform(-kind.jitter, kind.jitter), 0.0])
            side = float(rng.uniform(*kind.card_size))
            u0, v0, u1, v1 = cells[int(rng.integers(len(cells)))]
            flip = rng.random() < 0.5
            shade = float(rng.uniform(*kind.shade))
            index = {}
            for j in range(g):
                for i in range(g):
                    gx, gy = i / (g - 1) - 0.5, j / (g - 1) - 0.5
                    bulge = (1.0 - 4.0 * gx * gx) * (1.0 - 4.0 * gy * gy)
                    p = centre + np.array([gx * side, gy * side, kind.lift + kind.dome * bulge])
                    # The dome's slope in its normal: out of the surface, leaning out at its edges.
                    normal = np.array([2.0 * gx * kind.dome * 4.0, 2.0 * gy * kind.dome * 4.0, 1.0])
                    normal /= np.linalg.norm(normal)
                    u = u0 + (gx + 0.5) * (u1 - u0)
                    if flip:
                        u = u0 + u1 - u
                    # Upside down: the picture's lower edge (its leaves' stalks, where the sway holds firm) at the card's top, their tips
                    # hanging below.
                    v = v0 + (gy + 0.5) * (v1 - v0)
                    index[i, j] = leaves.add(p, normal, (u, v), (0.2, gy + 0.5), 1.0, (shade, shade, shade))
            for j in range(g - 1):
                for i in range(g - 1):
                    a, b, c, d = index[i, j], index[i + 1, j], index[i + 1, j + 1], index[i, j + 1]
                    leaves.triangle(a, b, c)
                    leaves.triangle(a, c, d)
    return leaves, stems, {'triangles': leaves.triangles + stems.triangles}


@dataclass
class IvyCurtain:
    """Ivy or creeper trailing down from an eave, a rail or a wall's top, as Matataki's cards of it are: a mass of leaf clusters along its
    top, strands trailing down from it to lengths of their own, their clusters smaller towards their tips, each on a thin stem; standing a
    little off what it hangs over. Its own unit: up y from 0 (the card's foot) to 1 (its top, where it hangs from), across x."""

    strands: tuple[int, int] = (6, 8)
    width: float = 0.42                         # half its width across, of its length (the cards are about as wide as tall)
    length: tuple[float, float] = (0.45, 0.95)  # each strand's, down from its top
    top: int = 6                                # clusters in the mass along its top
    step: float = 0.1                           # between a strand's clusters
    size: tuple[float, float] = (0.34, 0.15)    # a cluster's size at its strand's top and at its tip
    lift: tuple[float, float] = (0.015, 0.06)   # how far off what it hangs over
    shade: tuple[float, float] = (0.6, 0.85)
    stem_radius: float = 0.008


def ivy_curtain(seed: int, kind: IvyCurtain, cells: list[tuple[float, float, float, float]]) -> tuple[Mesh, Mesh, dict]:
    """A trailing curtain of ivy cluster cards (IvyCurtain): its leaves' mesh, its stems' mesh, and notes."""
    rng = np.random.default_rng(seed)
    leaves, stems = Mesh(), Mesh()

    def card(centre: np.ndarray, side: float, along: float, most: float = 0.35) -> None:
        # A cluster card facing out, its picture upside down as the ivy's (its leaves' stalks at its top, their tips below), its leaves'
        # sway by how far down the curtain it hangs.
        u0, v0, u1, v1 = cells[int(rng.integers(len(cells)))]
        flip = rng.random() < 0.5
        shade = float(rng.uniform(*kind.shade))
        turn = float(rng.uniform(-most, most))
        c, s = math.cos(turn), math.sin(turn)
        index = {}
        for j in range(2):
            for i in range(2):
                gx, gy = i - 0.5, j - 0.5
                offset = np.array([gx * c - gy * s, gx * s + gy * c, 0.0]) * side
                u = u0 + (gx + 0.5) * (u1 - u0)
                if flip:
                    u = u0 + u1 - u
                v = v0 + (gy + 0.5) * (v1 - v0)
                index[i, j] = leaves.add(centre + offset, np.array([0.0, 0.0, 1.0]), (u, v), (0.2, along), 1.0, (shade, shade, shade))
        leaves.triangle(index[0, 0], index[1, 0], index[1, 1])
        leaves.triangle(index[0, 0], index[1, 1], index[0, 1])

    # The mass along its top, under it (above, it would show over the eave or rail it hangs from).
    for k in range(kind.top):
        x = -kind.width + (k + 0.5) * 2.0 * kind.width / kind.top + rng.uniform(-0.05, 0.05)
        side = kind.size[0] * rng.uniform(1.0, 1.25)
        # Its corners turned as far as 0.35 reach half its side times cos 0.35 + sin 0.35 (0.64 of it) up.
        card(np.array([x, 1.0 - side * 0.65 - rng.uniform(0.0, 0.05), float(rng.uniform(*kind.lift))]), side, 0.0)
    # Its strands, trailing down from its top.
    count = int(rng.integers(kind.strands[0], kind.strands[1] + 1))
    for k in range(count):
        x0 = -kind.width + (k + 0.5) * 2.0 * kind.width / count + rng.uniform(-0.04, 0.04)
        length = float(rng.uniform(*kind.length))
        sway, phase = rng.uniform(0.02, 0.06), rng.uniform(0.0, 2.0 * math.pi)
        lift = float(rng.uniform(*kind.lift))
        path = lambda t, x0=x0, length=length, sway=sway, phase=phase, lift=lift: (x0 + sway * (math.sin(5.0 * t + phase) - math.sin(phase)), 1.0 - length * t, lift * 0.6)
        _tube(stems, path, kind.stem_radius, 5, 3)
        steps = max(2, int(length / kind.step))
        for n in range(1, steps + 1):
            t = n / steps
            x, y, _ = path(t)
            side = kind.size[0] + (kind.size[1] - kind.size[0]) * t
            side *= rng.uniform(0.85, 1.1)
            # Its painted vine (the cluster's middle) down the stem: centred on it, turned little.
            card(np.array([x, min(y, 1.0 - side * 0.65), lift + rng.uniform(-0.01, 0.01)]), side, t, 0.12)
    return leaves, stems, {'triangles': leaves.triangles + stems.triangles}
