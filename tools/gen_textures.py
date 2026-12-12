#!/usr/bin/env python3
"""Generates the sample seamless textures in assets/textures/ (deterministic, no external art).
Usage: tools/gen_textures.py"""
import numpy as np
from PIL import Image
rng = np.random.default_rng(7)
N = 128

def tile_noise(n, scale):
    """Seamless value noise by wrapping a bilinear upsample of a small random grid."""
    g = rng.random((scale, scale))
    ys, xs = np.meshgrid(np.arange(n) * scale / n, np.arange(n) * scale / n, indexing="ij")
    y0, x0 = np.floor(ys).astype(int) % scale, np.floor(xs).astype(int) % scale
    y1, x1 = (y0 + 1) % scale, (x0 + 1) % scale
    fy, fx = ys - np.floor(ys), xs - np.floor(xs)
    fy, fx = fy * fy * (3 - 2 * fy), fx * fx * (3 - 2 * fx)
    return (g[y0, x0] * (1 - fx) + g[y0, x1] * fx) * (1 - fy) + (g[y1, x0] * (1 - fx) + g[y1, x1] * fx) * fy

def fbm(n=N):
    return 0.5 * tile_noise(n, 4) + 0.3 * tile_noise(n, 8) + 0.2 * tile_noise(n, 16)

def save(name, rgb):
    Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8)).save(f"assets/textures/{name}.png")

def colorize(base, lo, hi):
    lo, hi = np.array(lo, float), np.array(hi, float)
    return lo + (hi - lo) * base[..., None]

# concrete: grey mottling + fine grain
c = fbm(); save("concrete", colorize(c, (118, 120, 124), (168, 170, 174)) + rng.normal(0, 3, (N, N, 1)))
# grass: green fbm with blade-like streaks
g = fbm(); g2 = tile_noise(N, 32); save("grass", colorize(0.6 * g + 0.4 * g2, (52, 96, 38), (110, 170, 70)))
# wood planks: vertical grain, planks separated by dark seams
w = np.zeros((N, N)); xs = np.arange(N)
for i in range(N):
    w[:, i] = 0.5 + 0.25 * np.sin((i % 32) * 0.4 + tile_noise(N, 8)[:, i] * 6)
wood = colorize(w, (110, 70, 36), (172, 120, 66))
for seam in (0, 32, 64, 96): wood[:, seam, :] *= 0.55
wood[::43, :, :] *= 0.8
save("wood", wood)
# bricks: offset courses with mortar
b = fbm(); brick = colorize(b, (150, 62, 44), (196, 96, 66)); mortar = np.array([178, 172, 160], float)
bh, bw = 16, 32
for y in range(N):
    row = y // bh; off = (row % 2) * (bw // 2)
    for x in range(N):
        if y % bh < 2 or (x + off) % bw < 2: brick[y, x] = mortar * (0.9 + 0.1 * b[y, x])
save("brick", brick)
# metal plates: brushed grey with rivets and seams
m = 0.5 + 0.2 * tile_noise(N, 16)[:, :] * np.linspace(0.8, 1.2, N)[None, :]
metal = colorize(m, (96, 102, 112), (150, 158, 170))
metal[::64, :, :] *= 0.6; metal[:, ::64, :] *= 0.6
for cy in (8, 56, 72, 120):
    for cx in (8, 56, 72, 120):
        yy, xx = np.ogrid[:N, :N]; metal[(yy - cy) ** 2 + (xx - cx) ** 2 <= 6] = (170, 176, 188)
save("metal", metal)
print("wrote 5 textures to assets/textures/")
