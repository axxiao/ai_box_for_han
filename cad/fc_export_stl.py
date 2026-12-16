#!/usr/bin/env python3
"""Export the shapes inside han_ai_box.FCStd to STL, for cross-checking.

Run under FreeCAD's console interpreter:

    freecadcmd cad/fc_export_stl.py <output_dir>

Then run the normal printability checks against those files:

    python3 cad/verify.py <out>/han_ai_box_body.stl <out>/han_ai_box_back.stl

That is how the FreeCAD model is proven to be the *same part* as the Python
build rather than merely a similar one: every hole and boss check runs against
geometry that came out of FreeCAD.
"""
import os

import FreeCAD

HERE = os.path.dirname(os.path.abspath(__file__))
FCSTD = os.path.join(HERE, "han_ai_box.FCStd")

# freecadcmd's sys.argv layout is awkward — it keeps the script path in the
# list. Classify the arguments by what they look like instead of by position.
import sys

out_dir = "/tmp/han_fc"
DEFLECTION = 0.02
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
print(f"Exporting to {out_dir} at deflection {DEFLECTION} mm")

n = 0
for o in doc.Objects:
    if o.TypeId != "Part::Feature":
        continue
    path = os.path.join(out_dir, o.Label + ".stl")
    o.Shape.exportStl(path, DEFLECTION)
    print(f"  {o.Label}: {o.Shape.Volume / 1000.0:.2f} cm^3 -> {path}")
    n += 1

print(f"exported {n} shape(s)")
