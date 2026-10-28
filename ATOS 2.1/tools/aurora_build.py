#!/usr/bin/env python3
"""AURORA theme data for ATOS: ICONS.DAT (v5, new icon set) + WALL.DAT (wallpaper).

The icon palette (216 entries, RAMDAC 20..235) is shared with the wallpaper:
part of it is reserved for the wallpaper's blue-slate gradient, the rest is
quantised from the icons.  Colours are chosen in 12-bit space, i.e. exactly
what the ATOS palette (rgb12) can show, and the wallpaper is error-diffused
against those real values.

WALL.DAT:  >4s 'WALL', >H version=1, >H width, >H height, >H pal_base,
           >I raw_size, >I lzss_size, then LZSS(width*height absolute indices)

usage: aurora_build.py <atos-root> <icons-png-dir> <out-dir>
"""
import os, sys, struct, glob
import numpy as np
from PIL import Image

ROOT, ICONDIR, OUTDIR = sys.argv[1], sys.argv[2], sys.argv[3]
W, H = 800, 600
PAL_BASE = 20
N_TOTAL = 216
N_WALL = 56

# reuse the generator's LZSS, section writer and ID order
src = open(os.path.join(ROOT, "tools", "mk_icons_color.py")).read()
ns = {"__file__": os.path.join(ROOT, "tools", "mk_icons_color.py"), "__name__": "aurora"}
exec(src, ns)
ns["SRC"] = ICONDIR
ns["DAT"] = os.path.join(OUTDIR, "ICONS.DAT")
ns["IDS"] = os.path.join(ROOT, "system", "icons_ids.h")      # read only: stable ID order
ns["SHIM"] = os.path.join(ROOT, "system", "icons_color.h")


def wallpaper():
    """Soft blue-slate backdrop: light upper-left, deep lower-right, a wide
    glow and one curved light streak (the look of the reference photo)."""
    y, x = np.mgrid[0:H, 0:W].astype(np.float64)
    u, v = x / W, y / H
    t = np.clip(0.55 * u + 0.75 * v - 0.05, 0, 1)
    top = np.array([128, 160, 196], float)
    mid = np.array([84, 108, 140], float)
    bot = np.array([46, 54, 72], float)
    c = np.where(t[..., None] < 0.5,
                 top + (mid - top) * (t[..., None] / 0.5),
                 mid + (bot - mid) * ((t[..., None] - 0.5) / 0.5))
    # glow upper-left
    g = np.exp(-(((u - 0.26) / 0.30) ** 2 + ((v - 0.18) / 0.32) ** 2))
    c += g[..., None] * np.array([22, 26, 30])
    # curved streak: distance to a parabola sweeping up to the right
    curve = 0.62 - 0.55 * (u - 0.15) - 0.55 * (u - 0.55) ** 2
    dist = (v - curve)
    streak = np.exp(-(dist / 0.045) ** 2) * np.clip(1 - np.abs(u - 0.62) / 0.42, 0, 1)
    c += streak[..., None] * np.array([30, 34, 34])
    halo = np.exp(-(dist / 0.16) ** 2) * np.clip(1 - np.abs(u - 0.55) / 0.55, 0, 1)
    c += halo[..., None] * np.array([12, 16, 18])
    # vignette
    vg = ((u - 0.45) ** 2 + (v - 0.4) ** 2)
    c *= (1 - 0.25 * np.clip(vg, 0, 1))[..., None]
    return np.clip(c, 0, 255)


def snap12(rgb):
    return tuple(int(round(v / 17.0)) * 17 for v in rgb)


def kmeans_12(samples, k, iters=12, seed=1):
    rng = np.random.default_rng(seed)
    cent = samples[rng.choice(len(samples), k, replace=False)].astype(float)
    for _ in range(iters):
        d = ((samples[:, None, :] - cent[None, :, :]) ** 2).sum(-1)
        lab = d.argmin(1)
        for i in range(k):
            m = samples[lab == i]
            if len(m):
                cent[i] = m.mean(0)
    out = []
    for c in cent:
        s = snap12(c)
        if s not in out:
            out.append(s)
    return out


def main():
    os.makedirs(OUTDIR, exist_ok=True)
    files = ns["ordered_files"]()
    icons = ns["load_masters"](files)
    names = [n for n, _ in icons]

    wall = wallpaper()
    ws = wall[::6, ::6].reshape(-1, 3)
    wall_pal = kmeans_12(ws, N_WALL)

    vis = []
    for _, im in icons:
        a = np.asarray(im).reshape(-1, 4)
        vis.append(a[a[:, 3] >= 128][:, :3])
    vis = np.concatenate(vis)
    tmp = Image.fromarray(vis.reshape(1, -1, 3).astype(np.uint8), "RGB")
    q = tmp.quantize(colors=N_TOTAL - len(wall_pal) + 24, method=Image.Quantize.MAXCOVERAGE,
                     dither=Image.Dither.NONE)
    p = q.getpalette()
    icon_pal = []
    for i in range(len(p) // 3):
        s = snap12(p[3 * i:3 * i + 3])
        if s not in icon_pal and s not in wall_pal:
            icon_pal.append(s)
    palette = (wall_pal + icon_pal)[:N_TOTAL]
    while len(palette) < N_TOTAL:
        palette.append((0, 0, 0))
    print("palette: %d wall + %d icon colours" % (len(wall_pal), len(palette) - len(wall_pal)))

    # icons
    per_size = {}
    for size in ns["SIZES"]:
        per_size[size] = ns["size_data"](icons, size, palette)
    ns["write_dat"](icons, palette, per_size)

    # wallpaper: Floyd-Steinberg against the real 12-bit palette
    P = np.array(palette, float)
    img = wall.copy()
    idx = np.zeros((H, W), np.uint8)
    for yy in range(H):
        row = img[yy]
        for xx in range(W):
            old = row[xx]
            d = ((P - old) ** 2).sum(1)
            k = int(d.argmin())
            idx[yy, xx] = k
            err = old - P[k]
            if xx + 1 < W:
                row[xx + 1] += err * 7 / 16
            if yy + 1 < H:
                nxt = img[yy + 1]
                if xx > 0:
                    nxt[xx - 1] += err * 3 / 16
                nxt[xx] += err * 5 / 16
                if xx + 1 < W:
                    nxt[xx + 1] += err * 1 / 16
    raw = (idx.astype(np.int32) + PAL_BASE).astype(np.uint8).tobytes()
    comp = ns["lzss"](raw)
    with open(os.path.join(OUTDIR, "WALL.DAT"), "wb") as f:
        f.write(struct.pack(">4sHHHHII", b"WALL", 1, W, H, PAL_BASE, len(raw), len(comp)))
        f.write(comp)
    print("WALL.DAT: raw %d B -> LZSS %d B" % (len(raw), len(comp)))
    prev = Image.fromarray(P[idx].astype(np.uint8), "RGB")
    prev.save(os.path.join(OUTDIR, "wall-preview.png"))
    Image.fromarray(wall.astype(np.uint8), "RGB").save(os.path.join(OUTDIR, "wall-source.png"))


main()
