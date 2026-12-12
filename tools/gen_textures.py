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

# ---- 2D art: a 16-tile sheet (8x2, 16px tiles) and a few sprites, saved in assets/sprites/
def px(a, rgb): return np.array(rgb + (255,), np.uint8)
def tile_img(fn):
    t = np.zeros((16, 16, 4), np.uint8); fn(t); return t
def fill(t, rgb): t[:, :] = px(t, rgb)
def speckle(t, rgb, amt=14, seed=1):
    r = np.random.default_rng(seed); n = r.integers(-amt, amt + 1, (16, 16, 1)); t[..., :3] = np.clip(t[..., :3].astype(int) + n, 0, 255)
def grass(t): fill(t, (122, 82, 48)); speckle(t, 0); t[0:4, :] = px(t, (84, 170, 70)); t[3, ::2] = px(t, (60, 130, 50)); speckle(t, 0, 10, 2)
def dirt(t): fill(t, (122, 82, 48)); speckle(t, 0, 16, 3); t[5, 3] = t[10, 11] = px(t, (90, 60, 36))
def stone(t):
    fill(t, (130, 132, 140)); speckle(t, 0, 10, 4); t[7, :] = px(t, (88, 90, 98)); t[15, :] = px(t, (88, 90, 98)); t[0:7, 7] = px(t, (88, 90, 98)); t[8:15, 3] = px(t, (88, 90, 98)); t[8:15, 11] = px(t, (88, 90, 98))
def brick(t):
    fill(t, (178, 78, 56)); speckle(t, 0, 12, 5)
    for y in (3, 7, 11, 15): t[y, :] = px(t, (196, 190, 176))
    for y, xs in ((0, (5,)), (4, (1, 9)), (8, (5, 13)), (12, (1, 9))): 
        for x in xs: t[y:y + 3, x] = px(t, (196, 190, 176))
def wood(t): fill(t, (160, 110, 60)); speckle(t, 0, 10, 6); t[:, 0] = t[:, 15] = px(t, (110, 70, 36)); t[7:9, :] = px(t, (120, 80, 44))
def spikes(t):
    for i in range(4):
        for y in range(8, 16):
            w = (y - 8) // 2 + 1
            t[y, i * 4 + 2 - w // 2: i * 4 + 2 + (w + 1) // 2] = px(t, (190, 196, 206)) if y < 15 else px(t, (110, 114, 124))
        t[15, :] = px(t, (110, 114, 124))
def water(t): fill(t, (50, 110, 200)); t[:, :, 3] = 200; t[2, ::3] = px(t, (140, 190, 255)); t[2, ::3, 3] = 220; t[9, 1::4] = px(t, (110, 160, 235))
def ladder(t): t[:] = 0; t[:, 3] = t[:, 12] = px(t, (150, 100, 52)); [t.__setitem__((y, slice(3, 13)), px(t, (176, 124, 66))) for y in (1, 5, 9, 13)]
def crate(t): fill(t, (176, 128, 70)); t[0, :] = t[15, :] = t[:, 0] = t[:, 15] = px(t, (96, 62, 32)); [t.__setitem__((i, i), px(t, (110, 72, 38))) for i in range(16)]; [t.__setitem__((i, 15 - i), px(t, (110, 72, 38))) for i in range(16)]
def sand(t): fill(t, (226, 204, 140)); speckle(t, 0, 14, 7)
def snow(t): fill(t, (232, 240, 250)); speckle(t, 0, 6, 8); t[12:, :] = px(t, (122, 82, 48)); speckle(t, 0, 6, 9)
def leaves(t): fill(t, (50, 130, 56)); speckle(t, 0, 20, 10); t[::5, ::5] = px(t, (30, 90, 40))
def lava(t): fill(t, (220, 80, 20)); speckle(t, 0, 30, 11); t[3, ::3] = px(t, (255, 200, 60))
def metalt(t): fill(t, (110, 118, 130)); t[0, :] = t[15, :] = t[:, 0] = t[:, 15] = px(t, (70, 76, 88)); t[3, 3] = t[3, 12] = t[12, 3] = t[12, 12] = px(t, (190, 196, 208))
def glass(t): t[:] = 0; t[0, :] = t[15, :] = t[:, 0] = t[:, 15] = px(t, (160, 210, 230)); t[2:5, 2:5] = px(t, (210, 235, 245)); t[:, :, 3] = np.where(t[:, :, 3] == 0, 70, 255); t[..., :3] = np.where(t[..., 3:4] == 70, np.array([150, 200, 225]), t[..., :3])
def door(t): fill(t, (90, 60, 36)); t[1:15, 2:14] = px(t, (122, 82, 48)); t[8, 11] = px(t, (240, 200, 70)); t[1:15, 7] = px(t, (90, 60, 36))
sheet = np.zeros((32, 128, 4), np.uint8)
for i, fn in enumerate([grass, dirt, stone, brick, wood, spikes, water, ladder, crate, sand, snow, leaves, lava, metalt, glass, door]):
    sheet[(i // 8) * 16:(i // 8) * 16 + 16, (i % 8) * 16:(i % 8) * 16 + 16] = tile_img(fn)
Image.fromarray(sheet).save("assets/sprites/tiles.png")
def sprite(name, rows, pal):
    a = np.zeros((len(rows), len(rows[0]), 4), np.uint8)
    for y, r in enumerate(rows):
        for x, ch in enumerate(r):
            if ch != ".": a[y, x] = pal[ch] + (255,)
    Image.fromarray(a).save(f"assets/sprites/{name}.png")
sprite("hero", ["....rrrr....", "...rrrrrr...", "...ssssss...", "...sksskss..", "...ssssss...", "....bbbb....", "..bbbbbbbb..", "..sbbbbbbs..", "..sbbbbbbs..", "...bbbbbb...", "...bb..bb...", "...bb..bb...", "...kk..kk...", "..kkk..kkk.."],
       {"r": (200, 50, 50), "s": (240, 200, 160), "k": (40, 40, 50), "b": (60, 110, 200)})
sprite("coin", ["..yyyy..", ".yYYYYy.", "yYYwwYYy", "yYYwYYYy", "yYYwYYYy", "yYYYYYYy", ".yYYYYy.", "..yyyy.."], {"y": (200, 150, 20), "Y": (250, 210, 50), "w": (255, 250, 200)})
sprite("slime", ["..........", "...gggg...", "..gggggg..", ".gGggggGg.", ".gwkggwkg.", "gggggggggg", "gggggggggg", ".gggggggg."], {"g": (90, 200, 90), "G": (130, 230, 130), "w": (255, 255, 255), "k": (20, 20, 30)})
print("wrote tile sheet + sprites to assets/sprites/")
