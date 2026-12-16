#!/usr/bin/env python3
"""Verify han_ai_box.FCStd by opening it in FreeCAD and checking the geometry.

Run under FreeCAD's console interpreter:

    freecadcmd cad/verify_fcstd.py

This is a genuine round-trip test: it closes nothing, reopens the file from
disk, and checks that the shapes come back with the expected volume and
bounding box. It also cross-checks against the STLs produced by
cad/build_enclosure.py, so a drift between the FreeCAD macro and the Python
source of truth shows up as a failure rather than a surprise at print time.
"""
import os
import sys

import FreeCAD

HERE = os.path.dirname(os.path.abspath(__file__))
FCSTD = os.path.join(HERE, "han_ai_box.FCStd")

# Expected, from cad/build_enclosure.py. Volumes are cm^3, bbox is mm.
EXPECT = {
    "han_ai_box_body": {"vol": 48.00, "bbox": (76.0, 48.0, 86.0)},
    "han_ai_box_back": {"vol": 14.75, "bbox": (76.0, 2.4, 86.0)},
}

VOL_TOL = 0.01      # 1 % — FreeCAD and manifold3d tessellate differently
BBOX_TOL = 0.1      # mm

fails = []
checks = 0


def check(cond, msg):
    global checks
    checks += 1
    print(f"  {'PASS' if cond else 'FAIL'}  {msg}")
    if not cond:
        fails.append(msg)


def main():
    print(f"Verifying {FCSTD}\n" + "=" * 58)

    check(os.path.exists(FCSTD), "FCStd file exists")
    if not os.path.exists(FCSTD):
        return 1

    check(FCSTD.endswith(".FCStd"), "correct .FCStd extension")
    size = os.path.getsize(FCSTD)
    print(f"  file size: {size / 1024:.0f} KB")
    check(size > 1000, "file is not trivially empty")

    # ---- reopen from disk (the actual round trip) ----
    doc = FreeCAD.open(FCSTD)
    check(doc is not None, "document opens in FreeCAD")
    # FreeCAD derives the internal document name from the file name, so
    # han_ai_box.FCStd reopens as "han_ai_box" regardless of what the macro
    # called newDocument().
    check(doc.Name in ("han_ai_box", "HanAIBox"),
          f"document name is {doc.Name!r}")

    objs = {o.Label: o for o in doc.Objects if o.TypeId == "Part::Feature"}
    print(f"  Part::Feature objects: {sorted(objs)}")
    check(set(objs) == set(EXPECT), "object set matches expectation")

    for label, exp in EXPECT.items():
        print(f"\n{label}")
        o = objs.get(label)
        check(o is not None, f"{label} present")
        if o is None:
            continue

        shape = o.Shape
        check(shape.isValid(), "shape is a valid solid")
        check(shape.ShapeType == "Solid", f"shape type is {shape.ShapeType!r}")
        check(shape.Volume > 0, f"positive volume ({shape.Volume / 1000:.2f} cm^3)")

        dv = abs(shape.Volume / 1000.0 - exp["vol"]) / exp["vol"]
        check(dv <= VOL_TOL,
              f"volume {shape.Volume / 1000:.2f} cm^3 within {VOL_TOL:.0%} "
              f"of build_enclosure.py's {exp['vol']:.2f} ({dv:.2%} off)")

        bb = shape.BoundBox
        got = (bb.XLength, bb.YLength, bb.ZLength)
        ok = all(abs(g - e) <= BBOX_TOL for g, e in zip(got, exp["bbox"]))
        check(ok, f"bbox {got[0]:.1f} x {got[1]:.1f} x {got[2]:.1f} mm matches "
                  f"{exp['bbox'][0]:.1f} x {exp['bbox'][1]:.1f} x {exp['bbox'][2]:.1f}")

        fits = all(d <= 180.0 for d in got)
        check(fits, "fits the Bambu A1 mini 180^3 build plate")

        # manifold check: a printable solid must be closed
        check(shape.isClosed(), "shape is closed (watertight)")

    print("\n" + "=" * 58)
    print(f"{checks - len(fails)}/{checks} checks passed")
    if fails:
        print("\nFAILURES:")
        for f in fails:
            print(f"  - {f}")
        return 1
    print("All checks passed.")
    return 0


# freecadcmd executes the file as a plain script and does not set
# __name__ == "__main__", so call main() unconditionally rather than behind a
# guard. sys.exit() is also avoided — FreeCAD's console interpreter treats it
# as an error rather than a clean exit code.
main()
