"""The pack's meshes ordered for the GPU (docs/HIGH_DETAIL_MESHES.md, stage 5): triangles in the order that reuses the most vertices already in
a post-transform cache (Tom Forsyth's linear-speed vertex cache optimisation, the method meshoptimizer's is built on), then vertices numbered in
the order the triangles first use them, so vertex fetches run forward through memory. The same triangles and vertices, only their order: the
model looks the same to the pixel. No dependencies beyond numpy."""

from __future__ import annotations

import numpy as np

CACHE_SIZE = 32
_DECAY = 1.5
_LAST_TRIANGLE = 0.75
_VALENCE_SCALE = 2.0
_VALENCE_POWER = 0.5


def _score(position: int, remaining: int) -> float:
    """A vertex's worth: how recently the cache took it (a just-used triangle's three alike, so a fan doesn't win by its order) and how few of
    its triangles are left (finish a vertex off, so it can leave the cache)."""
    if remaining == 0:
        return -1.0
    score = 0.0
    if position >= 0:
        if position < 3:
            score = _LAST_TRIANGLE
        else:
            score = (1.0 - (position - 3) / (CACHE_SIZE - 3)) ** _DECAY
    return score + _VALENCE_SCALE * remaining ** -_VALENCE_POWER


def cache_order(indices: np.ndarray, vertex_count: int) -> np.ndarray:
    """The triangles (indices, three a triangle) in the order Forsyth's method draws them: the best-scoring triangle among those of the
    vertices in the cache, else of all left."""
    triangles = indices.reshape(-1, 3)
    count = len(triangles)
    if count == 0:
        return indices.copy()
    of_vertex: list[list[int]] = [[] for _ in range(vertex_count)]
    for t, tri in enumerate(triangles):
        for v in tri:
            of_vertex[int(v)].append(t)
    remaining = [len(ts) for ts in of_vertex]
    position = [-1] * vertex_count
    vertex_score = [_score(-1, remaining[v]) for v in range(vertex_count)]
    triangle_score = [sum(vertex_score[int(v)] for v in tri) for tri in triangles]
    drawn = [False] * count
    order = []
    cache: list[int] = []
    best = max(range(count), key=lambda t: triangle_score[t])
    while len(order) < count:
        if best < 0 or drawn[best]:
            # None in the cache left: the best of all those not drawn.
            best = max((t for t in range(count) if not drawn[t]), key=lambda t: triangle_score[t])
        drawn[best] = True
        order.append(best)
        tri = [int(v) for v in triangles[best]]
        for v in tri:
            of_vertex[v].remove(best)
            remaining[v] -= 1
        cache = tri + [v for v in cache if v not in tri]
        evicted = cache[CACHE_SIZE:]
        cache = cache[:CACHE_SIZE]
        for v in evicted:
            position[v] = -1
        touched = set(cache) | set(evicted)
        for i, v in enumerate(cache):
            position[v] = i
        for v in touched:
            vertex_score[v] = _score(position[v], remaining[v])
        best, best_score = -1, -1.0
        for v in touched:
            for t in of_vertex[v]:
                score = sum(vertex_score[int(u)] for u in triangles[t])
                triangle_score[t] = score
                if v in cache and score > best_score:
                    best, best_score = t, score
    return triangles[order].reshape(-1)


def fetch_order(indices: np.ndarray, vertex_count: int) -> np.ndarray:
    """Each vertex's new number: in the order the triangles first use it, those no triangle uses after."""
    remap = np.full(vertex_count, -1, np.int64)
    next_number = 0
    for v in indices:
        if remap[v] < 0:
            remap[v] = next_number
            next_number += 1
    for v in range(vertex_count):
        if remap[v] < 0:
            remap[v] = next_number
            next_number += 1
    return remap


def optimise(arrays: dict[str, np.ndarray]) -> dict[str, np.ndarray]:
    """A mesh's arrays (Mesh.arrays()) with its triangles in cache order (or as they were, where the generator's own order, ring by ring
    round a tube, misses the cache less) and its vertices in fetch order; the same mesh."""
    indices = arrays['indices'].astype(np.int64)
    vertex_count = len(arrays['POSITION'])
    if len(indices) == 0:
        return arrays
    ordered = cache_order(indices, vertex_count)
    if miss_ratio(ordered) >= miss_ratio(indices):
        ordered = indices
    remap = fetch_order(ordered, vertex_count)
    inverse = np.empty(vertex_count, np.int64)
    inverse[remap] = np.arange(vertex_count)
    out = {name: array[inverse] for name, array in arrays.items() if name != 'indices'}
    out['indices'] = remap[ordered].astype(arrays['indices'].dtype)
    return out


def miss_ratio(indices: np.ndarray, cache_size: int = 16) -> float:
    """Average cache misses a triangle (ACMR) with a first-in first-out cache of cache_size vertices, as GPUs' caches roughly behave: 3 at
    worst, about 0.5 to 0.7 for a well ordered mesh."""
    if len(indices) == 0:
        return 0.0
    cache: list[int] = []
    misses = 0
    for v in indices:
        v = int(v)
        if v not in cache:
            misses += 1
            cache.append(v)
            if len(cache) > cache_size:
                cache.pop(0)
    return misses / (len(indices) / 3)
