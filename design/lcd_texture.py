#!/usr/bin/env python3
"""LCD pixel-grid texture for the theme's `wave_bg_image` (1436x186 = the
718 x 93 pt wave display at 2x). Pale grey-blue passive-matrix look: a cell grid with
darker gaps, per-cell brightness noise, a soft vignette and a hint of a
lit-from-the-left gradient like a photographed panel.

    python3 design/lcd_texture.py [out.png] [--cell 4] [--dark]
"""
import sys
import numpy as np
from PIL import Image, ImageFilter

W, H = 1436, 186


def make(cell=4, gap=1, base=(214, 219, 227), gap_rgb=(150, 158, 172), dark=False, seed=7):
    rng = np.random.default_rng(seed)
    if dark:
        base, gap_rgb = (52, 58, 66), (26, 30, 36)
    img = np.zeros((H, W, 3), dtype=np.float32)
    img[:] = base

    # Per-cell brightness noise (each LCD cell is a slightly different shade).
    cells_y, cells_x = -(-H // cell), -(-W // cell)
    noise = rng.normal(0, 4.5, (cells_y, cells_x, 1)).astype(np.float32)
    noise = np.repeat(np.repeat(noise, cell, axis=0), cell, axis=1)[:H, :W]
    img += noise

    # Gaps between cells: darker lines, the vertical ones a bit stronger
    # (dot-matrix panels show columns more than rows).
    ys = np.arange(H) % cell < gap
    xs = np.arange(W) % cell < gap
    gap_col = np.array(gap_rgb, dtype=np.float32)
    img[ys, :] = img[ys, :] * 0.45 + gap_col * 0.55
    img[:, xs] = img[:, xs] * 0.3 + gap_col * 0.7

    # Fine grain over everything (glass / diffuser).
    img += rng.normal(0, 1.8, (H, W, 1)).astype(np.float32)

    # Lit from the left, slight vignette top/bottom.
    x = np.linspace(0, 1, W, dtype=np.float32)
    y = np.linspace(-1, 1, H, dtype=np.float32)
    shade = (1.04 - 0.08 * x)[None, :, None] * (1 - 0.05 * (y[:, None, None] ** 2))
    img *= shade

    out = Image.fromarray(np.clip(img, 0, 255).astype(np.uint8))
    # A touch of blur so the grid reads as photographed, not vector-sharp.
    return out.filter(ImageFilter.GaussianBlur(0.35))


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    cell = int(sys.argv[sys.argv.index("--cell") + 1]) if "--cell" in sys.argv else 4
    path = args[0] if args else "design/out/lcd_texture.png"
    make(cell=cell, dark="--dark" in sys.argv).save(path, optimize=True)
    print(path)
