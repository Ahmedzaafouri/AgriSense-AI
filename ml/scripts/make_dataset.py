"""
Generate a small synthetic TOP-VIEW farmland dataset with 4 classes:
fire, flood, normal, rain.
Output: dataset/train/<class>/*.jpg  and  dataset/val/<class>/*.jpg
Usage:  python ml/scripts/make_dataset.py
"""
import os
from pathlib import Path

os.chdir(Path(__file__).resolve().parents[1])  # run from ml/ wherever it is called

import os
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

SIZE = 160            # image size (pixels)
N_TRAIN = 40          # train images per class
N_VAL = 10            # val images per class
CLASSES = ["fire", "flood", "normal", "rain"]
rng = np.random.default_rng(42)


def farmland():
    """Top view of a field: crop rows (green) on soil (brown)."""
    soil = np.array([rng.integers(110, 150), rng.integers(80, 105), rng.integers(50, 70)])
    crop = np.array([rng.integers(40, 80), rng.integers(120, 170), rng.integers(30, 60)])
    img = np.zeros((SIZE, SIZE, 3), np.float32)
    period = rng.integers(10, 20)
    width = rng.uniform(0.4, 0.7)
    angle = rng.uniform(0, np.pi)
    y, x = np.mgrid[0:SIZE, 0:SIZE]
    t = (x * np.cos(angle) + y * np.sin(angle)) % period / period
    rows = (t < width).astype(np.float32)[..., None]
    img = rows * crop + (1 - rows) * soil
    img += rng.normal(0, 12, img.shape)                      # texture
    img *= rng.uniform(0.85, 1.15)                           # sunlight
    return Image.fromarray(np.clip(img, 0, 255).astype(np.uint8))


def blob_mask(n, rmin, rmax, blur):
    m = Image.new("L", (SIZE, SIZE), 0)
    d = ImageDraw.Draw(m)
    cx, cy = rng.integers(20, SIZE - 20, 2)
    for _ in range(n):
        r = rng.integers(rmin, rmax)
        ox, oy = rng.integers(-35, 36, 2)
        d.ellipse([cx + ox - r, cy + oy - r, cx + ox + r, cy + oy + r], fill=255)
    return m.filter(ImageFilter.GaussianBlur(blur))


def make_fire():
    base = farmland()
    # burnt dark area
    burnt = blob_mask(8, 15, 35, 6)
    base = Image.composite(Image.new("RGB", base.size, (40, 30, 25)), base, burnt)
    # flames (red -> orange -> yellow core)
    for color, scale in [((200, 30, 0), 1.0), ((255, 120, 0), 0.7), ((255, 220, 60), 0.4)]:
        m = blob_mask(10, int(8 * scale) + 2, int(22 * scale) + 4, 3)
        base = Image.composite(Image.new("RGB", base.size, color), base, m)
    # gray smoke haze
    smoke = blob_mask(6, 25, 50, 15).point(lambda v: int(v * rng.uniform(0.3, 0.6)))
    return Image.composite(Image.new("RGB", base.size, (150, 150, 150)), base, smoke)


def make_flood():
    base = farmland()
    water = np.array([rng.integers(70, 120), rng.integers(90, 130), rng.integers(110, 170)], np.float32)
    w = np.ones((SIZE, SIZE, 3), np.float32) * water
    w += rng.normal(0, 6, w.shape)
    # light reflections on water
    y = np.arange(SIZE)[:, None, None]
    w += 15 * np.sin(y / rng.uniform(3, 7))
    water_img = Image.fromarray(np.clip(w, 0, 255).astype(np.uint8))
    m = blob_mask(14, 30, 60, 4)                           # water covers most of the field
    return Image.composite(water_img, base, m)


def make_normal():
    return farmland()


def make_rain():
    base = np.asarray(farmland()).astype(np.float32)
    base = base * 0.55 + base.mean(axis=2, keepdims=True) * 0.25     # dark, gray, wet
    img = Image.fromarray(np.clip(base, 0, 255).astype(np.uint8))
    d = ImageDraw.Draw(img)
    dx = rng.integers(-6, 7)
    for _ in range(rng.integers(120, 220)):                          # rain streaks
        x, y = rng.integers(0, SIZE, 2)
        L = rng.integers(8, 18)
        c = int(rng.integers(170, 230))
        d.line([x, y, x + dx, y + L], fill=(c, c, c + 10), width=1)
    for _ in range(rng.integers(5, 12)):                             # drops on the lens
        x, y = rng.integers(0, SIZE, 2)
        r = rng.integers(3, 9)
        d.ellipse([x - r, y - r, x + r, y + r], outline=(200, 200, 210))
    return img.filter(ImageFilter.GaussianBlur(0.6))


MAKERS = {"fire": make_fire, "flood": make_flood, "normal": make_normal, "rain": make_rain}

for split, n in [("train", N_TRAIN), ("val", N_VAL)]:
    for c in CLASSES:
        out = os.path.join("dataset", split, c)
        os.makedirs(out, exist_ok=True)
        for i in range(n):
            MAKERS[c]().save(os.path.join(out, f"{c}_{i:03d}.jpg"), quality=92)
print("done -> dataset/")
