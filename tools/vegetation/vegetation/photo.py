"""Pictures from photographed surfaces under CC0 (tools/vegetation/sources, each folder's SOURCE.md saying where from): read as a material's
colour, normal map and occlusion-roughness-metal, as the painters' pictures are, for the generator to match to the game's colours."""

from __future__ import annotations

from pathlib import Path

import numpy as np
from PIL import Image

from .paint import Picture

SOURCES = Path(__file__).resolve().parents[1] / 'sources'


def _read(path: Path) -> np.ndarray:
    return np.asarray(Image.open(path).convert('RGB'), dtype=np.float32) / 255.0


def photo_picture(name: str) -> Picture:
    """A photographed surface's picture set (sources/name: diff.png, its colour in sRGB; nor_gl.png, its normal map with y up the picture,
    as glTF's; arm.png, its occlusion, roughness and metal), opaque."""
    folder = SOURCES / name
    colour = _read(folder / 'diff.png')
    normal = _read(folder / 'nor_gl.png')
    arm = _read(folder / 'arm.png')
    alpha = np.ones(colour.shape[:2] + (1,), np.float32)
    return Picture(np.concatenate([colour, alpha], -1), np.concatenate([normal, alpha], -1),
                   np.concatenate([arm[..., :1], arm[..., 1:2], np.zeros_like(alpha), alpha], -1))
