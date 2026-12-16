"""Render the reading-mode header face from the SAME numbers as display.cpp.

Not a substitute for the panel - it is a fast check that the geometry is sane
(shapes inside the head, nothing overlapping, ears actually reading as ears)
before spending a flash cycle. Scale 4x for inspection.
"""
from PIL import Image, ImageDraw
import math

S = 4                      # supersample
W, H = 240 * S, 96 * S     # header band + a little of the text area

BG        = (22, 30, 44)
HEAD_SH   = (58, 40, 46)
HEAD      = (246, 244, 240)
EAR       = (246, 244, 240)
PUPIL     = (36, 30, 34)
NOSE      = (240, 132, 152)
MOUTH     = (126, 44, 62)
MOUTH_IN  = (58, 18, 28)
DIVIDER   = (30, 44, 66)

HDR_CX, HDR_CY, HDR_R = 120, 58, 23
EAR_BASE_DX, EAR_BASE_Y = 12, 38
EAR_TIP_DX, EAR_TIP_Y = 24, 7
EAR_THICK = 9


def p_line(d, x0, y0, x1, y1, thick, colour):
    d.line([(x0 * S, y0 * S), (x1 * S, y1 * S)], fill=colour, width=thick * S,
           joint="curve")


def p_circle(d, cx, cy, r, colour):
    d.ellipse([(cx - r) * S, (cy - r) * S, (cx + r) * S, (cy + r) * S], fill=colour)


def p_arc(d, cx, cy, rx, ry, thick, start, end, colour):
    d.arc([(cx - rx) * S, (cy - ry) * S, (cx + rx) * S, (cy + ry) * S],
          start, end, fill=colour, width=thick * S)


def draw_header_face(d, speaking=False, asleep=False):
    # ears
    for side in (-1, 1):
        bx, tx = HDR_CX + side * EAR_BASE_DX, HDR_CX + side * EAR_TIP_DX
        p_line(d, bx, EAR_BASE_Y, tx, EAR_TIP_Y, EAR_THICK + 2, HEAD_SH)
        p_line(d, bx, EAR_BASE_Y, tx, EAR_TIP_Y, EAR_THICK, EAR)
    # head
    p_circle(d, HDR_CX, HDR_CY, HDR_R + 1, HEAD_SH)
    p_circle(d, HDR_CX, HDR_CY, HDR_R, HEAD)
    # eyes
    ey = HDR_CY - 3
    for side in (-1, 1):
        ex = HDR_CX + side * 9
        if asleep:
            p_arc(d, ex, ey, 5, 3, 2, 20, 160, PUPIL)
        else:
            p_circle(d, ex, ey, 4, PUPIL)
    # nose
    d.rounded_rectangle([(HDR_CX - 2) * S, (HDR_CY + 5) * S,
                         (HDR_CX + 3) * S, (HDR_CY + 9) * S],
                        radius=2 * S, fill=NOSE)
    # mouth
    if speaking:
        mh = 3 + 6
        d.rounded_rectangle([(HDR_CX - 4) * S, (HDR_CY + 11) * S,
                             (HDR_CX + 4) * S, (HDR_CY + 11 + mh) * S],
                            radius=(mh // 2) * S, fill=MOUTH_IN)
    else:
        p_arc(d, HDR_CX, HDR_CY + 13, 5, 3, 2, 25, 155, MOUTH)


variants = [("idle", dict()), ("speaking", dict(speaking=True)),
            ("asleep", dict(asleep=True))]
out = Image.new("RGB", (W, H * len(variants)), BG)
for i, (name, kw) in enumerate(variants):
    tile = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(tile)
    draw_header_face(d, **kw)
    p_line(d, 0, 88, 240, 88, 2, DIVIDER)
    out.paste(tile, (0, i * H))

out = out.resize((W // 2, (H * len(variants)) // 2), Image.LANCZOS)
path = __file__.replace("render_header_face.py", "preview/header_face_mock.png")
import os
os.makedirs(os.path.dirname(path), exist_ok=True)
out.save(path)
print(path, out.size)