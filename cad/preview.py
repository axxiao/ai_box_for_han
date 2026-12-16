#!/usr/bin/env python3
"""Headless preview renderer for the enclosure parts.

Deliberately dependency-light: a tiny z-buffer software rasteriser in numpy.
No OpenGL, no display, works over SSH. Good enough to eyeball proportions and
spot a wrong cutout before committing filament.

    python3 cad/preview.py            # writes cad/han_ai_box_preview.png
"""
from __future__ import annotations

import sys
from pathlib import Path

import numpy as np
import trimesh
from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent
OUT = HERE / "han_ai_box_preview.png"

BOX_W, BOX_D, BOX_H = 76.0, 48.0, 86.0
EAR_H = 22.0

BG = np.array([250, 248, 242], dtype=np.float64)

# part colour, in 0-1 RGB
PARTS = [
    ("han_ai_box_body.stl", (0.93, 0.90, 0.84), np.eye(4)),
    ("han_ai_box_back.stl", (0.82, 0.85, 0.88), np.array(
        [[1, 0, 0, 0], [0, 1, 0, BOX_D], [0, 0, 1, 0], [0, 0, 0, 1]], dtype=float)),
    ("han_ai_box_ears.stl", (0.98, 0.80, 0.45), np.array(
        [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, BOX_H], [0, 0, 0, 1]], dtype=float)),
]

LIGHT = np.array([0.45, -0.72, 0.53])
LIGHT = LIGHT / np.linalg.norm(LIGHT)


def load_parts():
    """Returns (vertices, faces, face_colour) in world space."""
    all_v, all_f, all_c = [], [], []
    off = 0
    for fname, colour, xform in PARTS:
        p = HERE / fname
        if not p.exists():
            # the ears are optional — build_enclosure.py WITH_EARS controls it
            print(f"  skipping {fname} (not built)")
            continue
        m = trimesh.load(p, force="mesh")
        v = trimesh.transform_points(m.vertices, xform)
        all_v.append(v)
        all_f.append(m.faces + off)
        all_c.append(np.tile(colour, (len(m.faces), 1)))
        off += len(v)
    return np.vstack(all_v), np.vstack(all_f), np.vstack(all_c)


def render(V, F, C, W=1100, H=1150, eye_dir=(1.05, -1.35, 0.72), up_world=(0, 0, 1)):
    """Orthographic z-buffer render. Returns an (H, W, 3) float image."""
    center = (V.min(0) + V.max(0)) / 2
    fwd = center - (center + np.array(eye_dir, float))
    fwd = fwd / np.linalg.norm(fwd)
    up_world = np.array(up_world, float)
    right = np.cross(fwd, up_world)
    right /= np.linalg.norm(right)
    up = np.cross(right, fwd)

    rel = V - center
    sx = rel @ right
    sy = rel @ up
    sz = rel @ fwd

    span_x = sx.max() - sx.min()
    span_y = sy.max() - sy.min()
    margin = 60
    scale = min((W - 2 * margin) / span_x, (H - 2 * margin) / span_y)
    px = (sx - sx.min()) * scale + (W - span_x * scale) / 2
    py = H - ((sy - sy.min()) * scale + (H - span_y * scale) / 2)

    img = np.tile(BG, (H, W, 1))
    # fwd points AWAY from the camera, so larger sz = further away.
    # The buffer therefore starts at +inf and we keep the SMALLEST depth.
    zbuf = np.full((H, W), np.inf)

    tri = V[F]                                    # (n, 3, 3)
    n = np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0])
    nl = np.linalg.norm(n, axis=1, keepdims=True)
    nl[nl == 0] = 1.0
    n = n / nl
    # Two-sided diffuse: winding from CSG output is not guaranteed to be
    # outward-facing, and a one-sided term leaves half the model pitch black.
    lam = np.clip(np.abs(n @ LIGHT), 0, 1)
    shade = 0.34 + 0.66 * lam                     # ambient + diffuse

    X, Y, Z = px[F], py[F], sz[F]                 # (n, 3) screen coords per tri

    for i in range(len(F)):
        x0, x1 = X[i].min(), X[i].max()
        y0, y1 = Y[i].min(), Y[i].max()
        ix0, ix1 = int(np.floor(x0)), int(np.ceil(x1))
        iy0, iy1 = int(np.floor(y0)), int(np.ceil(y1))
        if ix1 <= 0 or iy1 <= 0 or ix0 >= W or iy0 >= H:
            continue
        ix0, ix1 = max(ix0, 0), min(ix1 + 1, W)
        iy0, iy1 = max(iy0, 0), min(iy1 + 1, H)
        if ix1 <= ix0 or iy1 <= iy0:
            continue

        gx, gy = np.meshgrid(np.arange(ix0, ix1) + 0.5, np.arange(iy0, iy1) + 0.5)
        ax, ay = X[i, 0], Y[i, 0]
        bx, by = X[i, 1], Y[i, 1]
        cx, cy = X[i, 2], Y[i, 2]
        d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
        if abs(d) < 1e-12:
            continue
        w0 = ((by - cy) * (gx - cx) + (cx - bx) * (gy - cy)) / d
        w1 = ((cy - ay) * (gx - cx) + (ax - cx) * (gy - cy)) / d
        w2 = 1.0 - w0 - w1
        m = (w0 >= -1e-9) & (w1 >= -1e-9) & (w2 >= -1e-9)
        if not m.any():
            continue
        depth = w0 * Z[i, 0] + w1 * Z[i, 1] + w2 * Z[i, 2]
        sub_z = zbuf[iy0:iy1, ix0:ix1]
        closer = m & (depth < sub_z)
        if not closer.any():
            continue
        sub_z[closer] = depth[closer]
        # C and shade are 0-1; the canvas is 0-255
        img[iy0:iy1, ix0:ix1][closer] = C[i] * shade[i] * 255.0

    return img


def main() -> int:
    print("Loading parts...")
    V, F, C = load_parts()
    print(f"  {len(V)} verts, {len(F)} triangles")

    views = [
        ("three-quarter", (1.05, -1.35, 0.72)),
        ("front", (0.0, -1.0, 0.10)),
    ]
    imgs = []
    for name, d in views:
        print(f"Rendering {name} view...")
        imgs.append((name, render(V, F, C, eye_dir=d)))

    W = sum(i.shape[1] for _, i in imgs)
    H = max(i.shape[0] for _, i in imgs)
    canvas = np.tile(BG, (H + 70, W, 1))

    x = 0
    labels = []
    for name, im in imgs:
        h, w, _ = im.shape
        canvas[70:70 + h, x:x + w] = im
        labels.append((x + w / 2, name))
        x += w

    out = Image.fromarray(np.clip(canvas, 0, 255).astype(np.uint8))
    d = ImageDraw.Draw(out)
    has_ears = (HERE / "han_ai_box_ears.stl").exists()
    title = (f"Han's AI Box - enclosure, {BOX_W:.0f} x {BOX_D:.0f} x {BOX_H:.0f} mm"
             + (f" (+{EAR_H:.0f} mm ears)" if has_ears else " (no ears)"))
    d.text((24, 22), title, fill=(20, 20, 20))
    for lx, name in labels:
        d.text((lx - 30, 44), name, fill=(90, 90, 90))
    out.save(OUT)
    print(f"\nwrote {OUT}  ({out.width}x{out.height})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
