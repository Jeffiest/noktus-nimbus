"""Leaf cards cut to their leaves (docs/HIGH_DETAIL_MESHES.md, "Overdraw before triangles"): a convex outline of a few vertices round a
cell's opaque texels instead of its whole square, so the clear part of a card, which costs the foliage lighting all the same, is mostly
gone. A card in card space: x across, -0.5 to 0.5; y from its base (0, the cell's high-v edge) to its tip (1)."""

from __future__ import annotations

import numpy as np


def _cross(o, a, b) -> float:
    return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])


def _hull(points: np.ndarray) -> list[tuple[float, float]]:
    """The convex hull, counter-clockwise (Andrew's monotone chain)."""
    pts = sorted(set(map(tuple, points.tolist())))
    if len(pts) < 3:
        return pts
    lower, upper = [], []
    for p in pts:
        while len(lower) >= 2 and _cross(lower[-2], lower[-1], p) <= 0:
            lower.pop()
        lower.append(p)
    for p in reversed(pts):
        while len(upper) >= 2 and _cross(upper[-2], upper[-1], p) <= 0:
            upper.pop()
        upper.append(p)
    return lower[:-1] + upper[:-1]


def _area(poly) -> float:
    return 0.5 * sum(poly[i][0] * poly[(i + 1) % len(poly)][1] - poly[(i + 1) % len(poly)][0] * poly[i][1] for i in range(len(poly)))


def _meet(a, b, c, d):
    """Where the line a->b, carried on past b, meets the line d->c, carried on past c: None if they don't, ahead of both."""
    r = (b[0] - a[0], b[1] - a[1])
    s = (c[0] - d[0], c[1] - d[1])
    denom = r[0] * s[1] - r[1] * s[0]
    if abs(denom) < 1e-12:
        return None
    t = ((d[0] - a[0]) * s[1] - (d[1] - a[1]) * s[0]) / denom
    u = ((d[0] - a[0]) * r[1] - (d[1] - a[1]) * r[0]) / denom
    if t < 1.0 or u < 1.0:
        return None
    return (a[0] + r[0] * t, a[1] + r[1] * t)


def _clip(poly, low, high):
    """The polygon clipped to the box low..high (Sutherland-Hodgman)."""
    for axis in (0, 1):
        for bound, keep in ((low[axis], lambda p, b=low[axis], a=axis: p[a] >= b), (high[axis], lambda p, b=high[axis], a=axis: p[a] <= b)):
            out = []
            for i, p in enumerate(poly):
                q = poly[(i + 1) % len(poly)]
                if keep(p):
                    out.append(p)
                if keep(p) != keep(q):
                    t = (bound - p[axis]) / (q[axis] - p[axis])
                    out.append((p[0] + (q[0] - p[0]) * t, p[1] + (q[1] - p[1]) * t))
            poly = out
    return poly


def reduce(poly, most: int, low=(-0.5, 0.0), high=(0.5, 1.0)):
    """A convex polygon holding poly with at most `most` vertices: each step drops the vertex whose two neighbouring edges, carried on until
    they meet, add the least area, never past the box low..high."""
    poly = list(poly)
    while len(poly) > most:
        best = None
        n = len(poly)
        for i in range(n):
            a, b, c, d = poly[(i - 2) % n], poly[(i - 1) % n], poly[(i + 1) % n], poly[(i + 2) % n]
            meet = _meet(a, b, c, d)
            if meet is None or not (low[0] - 1e-6 <= meet[0] <= high[0] + 1e-6 and low[1] - 1e-6 <= meet[1] <= high[1] + 1e-6):
                continue
            added = _area([b, meet, c]) - _area([b, poly[i], c])
            if best is None or added < best[0]:
                best = (added, i, meet)
        if best is None:
            return [(low[0], low[1]), (high[0], low[1]), (high[0], high[1]), (low[0], high[1])]  # the whole card
        _, i, meet = best
        b, c = (i - 1) % n, (i + 1) % n
        keep = [p for k, p in enumerate(poly) if k not in (b, i, c)]
        # Put the meeting point where the three were, keeping the order round.
        start = (c + 1) % n
        ordered = [poly[(start + k) % n] for k in range(n) if (start + k) % n not in (b, i, c)]
        poly = ordered + [meet]
        assert len(poly) == len(keep) + 1
    return poly


def outline(alpha: np.ndarray, cell: tuple[float, float, float, float], most: int = 8, pad: float = 2.0, cut: float = 0.5) -> list[tuple[float, float]]:
    """A cell's card outline, counter-clockwise in card space, at most `most` vertices, holding every texel of the picture's alpha (0 to 1)
    at or over `cut` within the cell (u0, v0, u1, v1 in uvs; v down the picture), `pad` texels round them so a smaller mip level's spread
    isn't cut. The whole card if the cell has none."""
    height, width = alpha.shape
    u0, v0, u1, v1 = cell
    x0, x1 = int(np.floor(u0 * width)), int(np.ceil(u1 * width))
    y0, y1 = int(np.floor(v0 * height)), int(np.ceil(v1 * height))
    solid = alpha[y0:y1, x0:x1] >= cut
    rows = np.nonzero(solid.any(1))[0]
    whole = [(-0.5, 0.0), (0.5, 0.0), (0.5, 1.0), (-0.5, 1.0)]
    if rows.size == 0:
        return whole
    points = []
    for r in rows:
        cols = np.nonzero(solid[r])[0]
        for x in (cols[0] - pad, cols[-1] + 1 + pad):
            for y in (r - pad, r + 1 + pad):
                points.append((x, y))
    points = np.asarray(points, dtype=np.float64)
    # To card space: x across from the cell's left (-0.5) to right (0.5), y from its high-v edge (0, the base) up to its low-v edge (1).
    cx = (points[:, 0] + x0 - u0 * width) / ((u1 - u0) * width) - 0.5
    cy = 1.0 - (points[:, 1] + y0 - v0 * height) / ((v1 - v0) * height)
    hull = _hull(np.stack([cx, cy], 1))
    if len(hull) < 3:
        return whole
    clipped = _clip(hull, (-0.5, 0.0), (0.5, 1.0))
    if len(clipped) < 3:
        return whole
    shape = reduce(clipped, most)
    return shape if _area(shape) > 0.0 else whole


def outlines(alpha: np.ndarray, cells, most: int = 8, cut: float = 0.5) -> list[list[tuple[float, float]]]:
    """Every cell's outline (outline)."""
    return [outline(alpha, cell, most, cut=cut) for cell in cells]


def mirrored(shape: list[tuple[float, float]]) -> list[tuple[float, float]]:
    """An outline for its card's picture mirrored across (the cards whose u is flipped): x negated, the order reversed to stay counter-clockwise."""
    return [(-x, y) for x, y in reversed(shape)]


def share(shape: list[tuple[float, float]]) -> float:
    """How much of the whole card an outline covers."""
    return _area(shape)
