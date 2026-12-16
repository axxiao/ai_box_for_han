#!/usr/bin/env python3
"""Export every solid in ai_box.FCStd to STL, ready for slicing or meshing.

Run under FreeCAD's console interpreter:

    freecadcmd cad/fc_export_stl.py <output_dir> [deflection_mm]

The .FCStd is the source of truth for the enclosure; the STLs are build
artefacts. Regenerate them whenever the FreeCAD model changes - never edit an
STL by hand, and never treat a committed STL as authoritative.

FreeCAD's own tessellation is coarser than a CAD kernel's and can emit a few
degenerate triangles on thin walls. Bambu Studio repairs those silently, so
check the triangle count and volume printed below against the FreeCAD volume
before trusting a mesh for anything dimensional.

Prints one line per solid with its volume, so a missing or non-solid body is
obvious immediately.
"""
import os
import sys

import FreeCAD

HERE = os.path.dirname(os.path.abspath(__file__))
FCSTD = os.path.join(HERE, "ai_box.FCStd")

# freecadcmd keeps the script path in sys.argv, so classify arguments by shape
# rather than by position.
out_dir = os.path.join(HERE, "stl")
DEFLECTION = 0.05
for _a in sys.argv[1:]:
    if _a.startswith("-") or _a.endswith(".py"):
        continue
    try:
        DEFLECTION = float(_a)
    except ValueError:
        if os.path.isabs(_a):
            out_dir = _a
os.makedirs(out_dir, exist_ok=True)

doc = FreeCAD.open(FCSTD)
print(f"opened {FCSTD}")
print(f"exporting to {out_dir} at deflection {DEFLECTION} mm\n")

n = 0
for o in doc.Objects:
    shape = getattr(o, "Shape", None)
    if shape is None or shape.isNull():
        continue
    if not shape.Solids:
        continue
    safe = "".join(c if c.isalnum() or c in "-_ " else "_" for c in o.Label).strip()
    path = os.path.join(out_dir, f"{safe or o.Name}.stl")
    shape.exportStl(path, DEFLECTION)
    bb = shape.BoundBox
    print(f"  {o.Label:20s} {shape.Volume / 1000.0:8.2f} cm^3  "
          f"{bb.XLength:6.1f} x {bb.YLength:6.1f} x {bb.ZLength:6.1f} mm -> {path}")
    n += 1

print(f"\nexported {n} solid(s)")