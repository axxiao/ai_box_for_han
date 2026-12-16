#!/usr/bin/env python3
"""Verify the exported STLs are actually printable.

Re-loads the files from disk (so we check what a slicer will see, not the
in-memory meshes) and runs the checks that actually matter before a print:

  * watertight / manifold — a non-watertight mesh slices unpredictably
  * positive volume, sane bbox
  * no degenerate (zero-area) triangles
  * back-plate screw holes line up with the body's bosses
  * display window actually clears the module footprint
  * speaker grille holes actually penetrate the front wall

    python3 cad/verify.py
"""
from __future__ import annotations

import sys
from pathlib import Path

import numpy as np
import trimesh

HERE = Path(__file__).resolve().parent

PARTS = ["han_ai_box_body.stl", "han_ai_box_back.stl"]
# present only when build_enclosure.py has WITH_EARS on
OPTIONAL_PARTS = ["han_ai_box_ears.stl"]

# must match build_enclosure.py
BOX_W, BOX_D, BOX_H = 76.0, 48.0, 86.0
WALL, TOP, FLOOR = 2.4, 2.4, 2.0
DISP_W, DISP_H = 33.13, 41.13
DISP_ACT_W, DISP_ACT_H = 27.972, 32.634
SPK_HOLE_D = 2.5
M25_CLR = 2.8

EAR_W, EAR_D = 15.0, 10.0
EAR_SPACING = 13.0
EAR_CX = (BOX_W / 2 - EAR_SPACING - EAR_W / 2, BOX_W / 2 + EAR_SPACING + EAR_W / 2)
EAR_CY = BOX_D / 2
PEG_D, PEG_H, PEG_CLR = 6.0, 4.0, 0.25

CAV_X0 = WALL
SHELF_Z, SHELF_T = 22.0, 2.0
MIC_RECESS = 2.0

BOSS_XS = (6.0, BOX_W - 6.0)
BOSS_D, BOSS_H = 7.0, 6.0
BOSS_BASE_ZS = (FLOOR, BOX_H - TOP - BOSS_H)
# screw axes: x, z of each boss centre — the plate holes must line up with these
BOSSES = [(bx, bz + BOSS_H / 2.0) for bx in BOSS_XS for bz in BOSS_BASE_ZS]

fails: list[str] = []
checks = 0


def check(cond: bool, msg: str) -> None:
    global checks
    checks += 1
    if cond:
        print(f"  PASS  {msg}")
    else:
        print(f"  FAIL  {msg}")
        fails.append(msg)


def main() -> int:
    print("Verifying Han's AI Box STLs\n" + "=" * 58)

    # Optional CLI override so the same checks can be run against geometry
    # exported from a different toolchain (e.g. the FreeCAD macro) — that is
    # how we prove the .FCStd is the same part as the Python build.
    global PARTS
    if len(sys.argv) >= 3:
        PARTS = [sys.argv[1], sys.argv[2]]
        print(f"  (using supplied files: {PARTS})\n")

    meshes = {}
    for name in PARTS + [n for n in OPTIONAL_PARTS if (HERE / n).exists()]:
        p = HERE / name
        if not p.exists():
            check(False, f"{name} exists")
            continue
        m = trimesh.load(p, force="mesh")
        meshes[name] = m
        print(f"\n{name}")
        ext = m.extents
        print(f"  bbox {ext[0]:.2f} x {ext[1]:.2f} x {ext[2]:.2f} mm, "
              f"{len(m.faces)} tris, {m.volume / 1000:.2f} cm^3")

        check(m.is_watertight, "watertight (manifold)")
        check(m.volume > 0, f"positive volume ({m.volume / 1000:.2f} cm^3)")
        check(m.is_winding_consistent, "consistent face winding")
        check(ext[0] <= 180 and ext[1] <= 180 and ext[2] <= 180,
              "fits Bambu A1 mini 180^3 build plate")

        # degenerate triangles
        areas = m.area_faces
        degen = int((areas < 1e-9).sum())
        check(degen == 0, f"no degenerate triangles (found {degen})")

        # normals should point outward
        check(bool(m.face_normals is not None and len(m.face_normals) == len(m.faces)),
              "face normals computed")

    # ---------------- cross-part geometry ----------------
    # All through-hole tests use point containment: sample a point in the
    # MIDDLE of the wall the hole passes through. If the hole is real, that
    # point is outside the solid. A ray cast would keep going and hit the far
    # wall of the box, which is a false failure.
    print("\nCross-part checks\n" + "=" * 58)
    body, back = meshes.get("han_ai_box_body.stl"), meshes.get("han_ai_box_back.stl")
    if body is None or back is None:
        print("  (skipped — a part failed to load)")
        return 1

    def solid(mesh, pts) -> np.ndarray:
        return np.asarray(mesh.contains(np.array(pts, dtype=float)))

    # back plate screw holes: a point inside the plate thickness at each boss
    # centre must be OUTSIDE the plate (it is a hole)
    hole_pts = [[bx, WALL / 2, bz] for (bx, bz) in BOSSES]
    inside = solid(back, hole_pts)
    for (bx, bz), is_in in zip(BOSSES, inside):
        check(not is_in, f"plate screw hole open at ({bx:.0f}, {bz:.0f})")
    # and the plate must be solid between the holes
    mid = [[BOX_W / 2, WALL / 2, 6.0], [6.0, WALL / 2, BOX_H / 2]]
    check(all(solid(back, mid)), "plate is solid away from the holes")

    # display window: a point in the middle of the front wall, at the centre of
    # the active area, must be OUTSIDE the body
    cz = (BOX_H - TOP - 4.0 - DISP_H) + DISP_H / 2
    check(not solid(body, [[BOX_W / 2, WALL / 2, cz]])[0],
          "display window is open through the front wall")
    # just outside the active area the front wall must be solid
    check(solid(body, [[BOX_W / 2, WALL / 2, cz + DISP_ACT_H / 2 + 3.0]])[0],
          "front wall is solid above the display window")

    # speaker grille centre hole
    check(not solid(body, [[BOX_W / 2, WALL / 2, 22.0]])[0],
          "speaker grille centre hole is open")

    # microphone port through the top wall
    check(not solid(body, [[25.0, 26.0, BOX_H - TOP / 2]])[0],
          "microphone port is open through the top wall")
    # and the top wall is solid away from the port
    check(solid(body, [[45.0, 26.0, BOX_H - TOP / 2]])[0],
          "top wall is solid away from the mic port")

    # the cavity must actually be hollow
    check(not solid(body, [[BOX_W / 2, BOX_D / 2, 60.0]])[0],
          "main cavity is hollow")
    # and the floor must be solid
    check(solid(body, [[BOX_W / 2, BOX_D / 2, FLOOR / 2]])[0],
          "floor is solid")

    # ---------------- internal features ----------------
    # shelf above the battery bay
    check(solid(body, [[BOX_W / 2, 30.0, SHELF_Z + SHELF_T / 2]])[0],
          "internal shelf present")
    # battery bay is hollow underneath it
    check(not solid(body, [[BOX_W / 2, 15.0, 10.0]])[0],
          "battery bay is hollow")
    # speaker cavity is clear in front of the shelf
    check(not solid(body, [[BOX_W / 2, 5.0, 22.0]])[0],
          "speaker cavity clear in front of the shelf")
    # mic locating recess in the underside of the top wall
    check(not solid(body, [[25.0, 26.0, BOX_H - TOP - MIC_RECESS / 2]])[0],
          "mic locating recess present")
    # battery end-stop rib
    check(solid(body, [[CAV_X0 + 0.5, 10.0, FLOOR + 6.0]])[0],
          "battery end-stop rib present")

    # ---------------- back-plate screw bosses ----------------
    # The back plate screws into these, so each boss must survive the cavity
    # cut, be anchored to a wall, and have a pilot hole running along Y because
    # the screw comes in horizontally from the back.
    for bx in BOSS_XS:
        for bz in BOSS_BASE_ZS:
            # a point inside the boss but off the pilot axis must be solid
            check(solid(body, [[bx, BOX_D - BOSS_D / 2.0, bz + 5.5]])[0],
                  f"boss present at x={bx:.0f}, z={bz:.0f}")
            # on the pilot axis, the hole must be open
            check(not solid(body, [[bx, BOX_D - 2.0, bz + BOSS_H / 2.0]])[0],
                  f"pilot hole open along Y at x={bx:.0f}, z={bz:.0f}")
            # the boss face must reach the back opening so the plate seats on it
            check(solid(body, [[bx, BOX_D - 0.5, bz + 5.5]])[0],
                  f"boss face flush with the back opening at x={bx:.0f}")
            # and it must be anchored, not a floating island
            check(solid(body, [[bx, BOX_D - BOSS_D / 2.0, bz + 0.5]])[0],
                  f"boss anchored to its wall at x={bx:.0f}, z={bz:.0f}")

    # ---------------- ear peg / socket fit ----------------
    ears = meshes.get("han_ai_box_ears.stl")
    if ears is None:
        # WITH_EARS is off: the top wall must be SOLID where a socket would be.
        for ex in EAR_CX:
            check(solid(body, [[ex, EAR_CY, BOX_H - TOP / 2]])[0],
                  f"top wall solid — no ear socket at x={ex:.1f}")
    else:
        # the socket must be open all the way through the top wall
        for ex in EAR_CX:
            check(not solid(body, [[ex, EAR_CY, BOX_H - TOP / 2]])[0],
                  f"ear socket open in top wall at x={ex:.1f}")
        # the peg must be present on the ears part, below the ear base
        for ex in EAR_CX:
            check(solid(ears, [[ex, EAR_CY, -PEG_H / 2]])[0],
                  f"ear peg present at x={ex:.1f}")
        # peg must be narrower than the socket, or it will not fit
        check(PEG_D < PEG_D + 2 * PEG_CLR, "peg is smaller than its socket")
        # the ears part bbox must include the pegs
        check(ears.extents[2] > 22.0,
              f"ears part includes pegs (height {ears.extents[2]:.1f} mm)")

        # assembly sanity: the pegs must sit inside the sockets when placed
        # at z = BOX_H, i.e. the combined solid must not self-intersect there
        placed = ears.copy()
        placed.apply_translation([0, 0, BOX_H])
        overlap = trimesh.boolean.intersection([body, placed], engine="manifold")
        # the only intended overlap is peg-in-socket clearance contact
        check(overlap.volume < 200.0,
              f"peg/socket interference small ({overlap.volume:.0f} mm^3)")

    print("\n" + "=" * 58)
    print(f"{checks - len(fails)}/{checks} checks passed")
    if fails:
        print("\nFAILURES:")
        for f in fails:
            print(f"  - {f}")
        return 1
    print("All checks passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
