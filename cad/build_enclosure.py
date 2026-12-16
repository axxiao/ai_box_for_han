#!/usr/bin/env python3
"""Han's AI Box — parametric enclosure builder.

Generates a real, printable STL using true CSG (trimesh + manifold3d), so the
geometry here is the same geometry that comes out of the slicer. The matching
OpenSCAD and FreeCAD sources in this directory are the *editable* mirrors of this
file for Alex's Mac workflow; this one is the one that is verified to build.

    python3 cad/build_enclosure.py

Outputs (into cad/):
    han_ai_box_body.stl      main shell, open at the back
    han_ai_box_back.stl      back plate with USB-C + switch cutouts
    han_ai_box_ears.stl      the two ears (printed separately, glued on)
    han_ai_box_preview.png   three-quarter render for eyeballing

Coordinate system: origin at the bottom-front-left OUTSIDE corner.
  +X = right (width)   +Y = back (depth)   +Z = up (height)
"""
from __future__ import annotations

import math
import sys
from pathlib import Path

import trimesh

HERE = Path(__file__).resolve().parent

# ═══════════════════════════════════════════════════════════════════════
# EDIT THESE — component dimensions (measure your actual parts!)
# ═══════════════════════════════════════════════════════════════════════
# 18650 Li-ion. Protected cells are ~69.5 long; unprotected ~65.
CELL_D = 18.6          # cell diameter + wrap
CELL_L = 69.5          # cell length (protected)

DISP_W = 33.13         # Waveshare 1.69" module width
DISP_H = 41.13         # Waveshare 1.69" module height
DISP_T = 4.5           # module thickness incl. glass + connector
DISP_ACT_W = 27.972    # visible active area width
DISP_ACT_H = 32.634    # visible active area height

ESP_W = 22.5           # ESP32-C3 Super Mini
ESP_H = 18.0
ESP_T = 4.2

MIC_W = 20.0           # INMP441 breakout (with header pins)
MIC_H = 15.0
MIC_T = 4.0

AMP_W = 24.0           # 8002A module
AMP_H = 16.0
AMP_T = 5.0

SPK_D = 28.0           # speaker driver diameter
SPK_T = 5.0

TP4056_W = 26.0        # TP4056 charger/protection module
TP4056_H = 19.0
TP4056_T = 4.0

REG_W = 22.0           # 3.3 V buck-boost module
REG_H = 17.0
REG_T = 6.0

# ═══════════════════════════════════════════════════════════════════════
# EDIT THESE — shell / build parameters
# ═══════════════════════════════════════════════════════════════════════
WALL = 2.4             # side wall thickness
FLOOR = 2.0            # floor thickness
TOP = 2.4              # top wall thickness
CORNER_R = 8.0         # outer corner radius
CLR = 1.0              # general clearance around parts

BOX_W = 76.0           # outer width   (must clear CELL_L)
BOX_D = 48.0           # outer depth   (must clear CELL_D + boards)
BOX_H = 86.0           # outer height  (display + speaker + battery)

M3_CLR = 3.4           # M3 clearance (back plate bosses use M2.5)
M25_CLR = 2.8          # M2.5 screw clearance through the back plate
M25_PILOT = 2.2        # M2.5 self-tapping pilot hole in a boss
BOSS_D = 7.0           # screw boss diameter
BOSS_H = 6.0           # boss length
# Bosses are anchored to the floor and to the top wall. A boss floating in the
# middle of the cavity would simply be erased by the cavity cut.
BOSS_BASE_ZS = (FLOOR, BOX_H - TOP - BOSS_H)
BOSS_XS = (6.0, BOX_W - 6.0)
PILOT_DEPTH = 5.0      # how far the screw bites into the boss

MIC_PORT_D = 4.0       # microphone acoustic port
MIC_RECESS = 2.0       # depth of the mic locating recess in the top wall
SPK_HOLE_D = 2.5       # speaker grille hole
SPK_PITCH = 4.6        # grille hole pitch

# internal shelf dividing the battery bay from the electronics deck
SHELF_Y0 = 8.5         # must clear the speaker cavity (speaker ends at y=7.4)
SHELF_Y1 = 48.0        # run it to the back opening
SHELF_Z = 22.0         # top of the battery bay
SHELF_T = 2.0

EAR_W = 15.0           # ear width
EAR_D = 10.0           # ear depth
EAR_H = 22.0           # ear height
EAR_R = 4.0            # ear corner radius
EAR_SPACING = 13.0     # gap between the inner edges of the two ears

# Han is 10 — the cutesy rabbit ears are out. Set True to restore them; the
# alignment pegs and the sockets in the top wall come back with it.
WITH_EARS = False

PEG_D = 6.0            # ear alignment peg diameter
PEG_H = 4.0            # peg protrusion into the top wall
PEG_CLR = 0.25         # socket clearance per side

SEG = 48               # cylinder segments

# ═══════════════════════════════════════════════════════════════════════
# Derived
# ═══════════════════════════════════════════════════════════════════════
CAV_X0, CAV_X1 = WALL, BOX_W - WALL
CAV_Y0, CAV_Y1 = WALL, BOX_D           # open at the back
CAV_Z0, CAV_Z1 = FLOOR, BOX_H - TOP

# display placement — centred in X, upper part of the front face
DISP_X0 = (BOX_W - DISP_W) / 2
DISP_Z0 = BOX_H - TOP - 4.0 - DISP_H   # 4 mm of front wall above the module

# speaker centre on the front face, below the display
SPK_CX = BOX_W / 2
SPK_CZ = 22.0

# mic port — top wall, front-left. Max acoustic separation from the speaker.
MIC_PX = 25.0
MIC_PY = 26.0

# ear centres — used by both build_body (sockets) and build_ears (pegs)
EAR_CX = (BOX_W / 2 - EAR_SPACING - EAR_W / 2, BOX_W / 2 + EAR_SPACING + EAR_W / 2)
EAR_CY = BOX_D / 2

OVERLAP = 0.05


# ═══════════════════════════════════════════════════════════════════════
# Primitives
# ═══════════════════════════════════════════════════════════════════════
def box(x0, y0, z0, dx, dy, dz) -> trimesh.Trimesh:
    """Axis-aligned box with its minimum corner at (x0, y0, z0)."""
    m = trimesh.creation.box(extents=[dx, dy, dz])
    m.apply_translation([x0 + dx / 2, y0 + dy / 2, z0 + dz / 2])
    return m


def cyl(cx, cy, z0, d, h, axis="z") -> trimesh.Trimesh:
    """Cylinder, diameter d, starting at z0 (or the equivalent on another axis)."""
    m = trimesh.creation.cylinder(radius=d / 2, height=h, sections=SEG)
    if axis == "z":
        m.apply_translation([cx, cy, z0 + h / 2])
    elif axis == "y":
        m.apply_transform(trimesh.transformations.rotation_matrix(math.pi / 2, [1, 0, 0]))
        m.apply_translation([cx, z0 + h / 2, cy])
    elif axis == "x":
        m.apply_transform(trimesh.transformations.rotation_matrix(math.pi / 2, [0, 1, 0]))
        m.apply_translation([cy, z0 + h / 2, cx])
    return m


def cyl_along_y(cx, y0, cz, d, h) -> trimesh.Trimesh:
    """Cylinder along +Y starting at y0, centred at (cx, cz) in the XZ plane.

    This exists because cyl(..., axis="y") reinterprets its second positional
    argument as the Z coordinate, which is a silent trap — a hole meant for one
    place lands in another. Prefer this for anything drilled through a wall.
    """
    m = trimesh.creation.cylinder(radius=d / 2, height=h, sections=SEG)
    m.apply_transform(trimesh.transformations.rotation_matrix(math.pi / 2, [1, 0, 0]))
    m.apply_translation([cx, y0 + h / 2, cz])
    return m


def rounded_box(x0, y0, z0, dx, dy, dz, r, sections=SEG) -> trimesh.Trimesh:
    """Box with rounded vertical edges (rounded in XY, square in Z)."""
    r = min(r, dx / 2 - 1e-6, dy / 2 - 1e-6)
    parts = [
        box(x0, y0 + r, z0, dx, dy - 2 * r, dz),
        box(x0 + r, y0, z0, dx - 2 * r, dy, dz),
    ]
    for cx in (x0 + r, x0 + dx - r):
        for cy in (y0 + r, y0 + dy - r):
            parts.append(cyl(cx, cy, z0, 2 * r, dz))
    return trimesh.boolean.union(parts, engine="manifold")


def diff(a, subs):
    return trimesh.boolean.difference([a, *subs], engine="manifold")


def union(parts):
    return trimesh.boolean.union(parts, engine="manifold")


# ═══════════════════════════════════════════════════════════════════════
# Body
# ═══════════════════════════════════════════════════════════════════════
def build_body() -> trimesh.Trimesh:
    shell = rounded_box(0, 0, 0, BOX_W, BOX_D, BOX_H, CORNER_R)

    cuts = []

    # ---- main cavity, open at the back ----
    cuts.append(box(CAV_X0, CAV_Y0, CAV_Z0,
                    CAV_X1 - CAV_X0, CAV_Y1 - CAV_Y0 + OVERLAP, CAV_Z1 - CAV_Z0))

    # ---- display: through-window + inner recess so the module nests flush ----
    act_x0 = BOX_W / 2 - DISP_ACT_W / 2
    act_z0 = DISP_Z0 + (DISP_H - DISP_ACT_H) / 2
    cuts.append(box(act_x0, -OVERLAP, act_z0,
                    DISP_ACT_W, WALL + 2 * OVERLAP, DISP_ACT_H))
    # recess in the back of the front wall, module-sized, 2.2 deep
    cuts.append(box(DISP_X0 - 0.6, WALL, DISP_Z0 - 0.6,
                    DISP_W + 1.2, 2.2, DISP_H + 1.2))

    # ---- speaker grille: hexagonal-ish hole pattern, front wall ----
    # The grille is on the front face (a constant-Y plane), so the holes are
    # placed in X/Z and extruded along Y.
    grille = []
    grille.append(cyl(SPK_CX, -OVERLAP, 0, SPK_HOLE_D, WALL + 2 * OVERLAP, axis="y")
                  .apply_translation([0, 0, SPK_CZ]))
    ring_r = SPK_D / 2 - 2.0
    for ring in (1, 2, 3):
        rr = ring * SPK_PITCH
        if rr > ring_r:
            break
        n = 6 * ring
        for i in range(n):
            a = 2 * math.pi * i / n + (0.3 if ring % 2 else 0.0)
            gx = SPK_CX + rr * math.cos(a)
            gz = SPK_CZ + rr * math.sin(a)
            h = cyl(gx, -OVERLAP, 0, SPK_HOLE_D, WALL + 2 * OVERLAP, axis="y")
            h.apply_translation([0, 0, gz])
            grille.append(h)

    # ---- microphone port, through the top wall ----
    mic_port = cyl(MIC_PX, MIC_PY, BOX_H - TOP - OVERLAP, MIC_PORT_D, TOP + 2 * OVERLAP)

    # NOTE: USB-C and power-switch openings live on the BACK PLATE, not here —
    # the body is open at the back by design (see build_back).

    # ---- side vents ----
    vents = []
    for z in (34.0, 42.0, 50.0, 58.0):
        vents.append(box(-OVERLAP, 14.0, z, WALL + 2 * OVERLAP, 20.0, 2.6))
        vents.append(box(BOX_W - WALL - OVERLAP, 14.0, z, WALL + 2 * OVERLAP, 20.0, 2.6))

    body = diff(shell, [*cuts, *grille, mic_port, *vents])

    # ---- battery end-stop rib: keeps the 18650 from sliding into the walls ----
    # One rib only. The cell is 69.5 mm in a 71.2 mm cavity, so there is just
    # 1.7 mm of slack — a 1 mm rib plus a foam pad on the far end is plenty.
    rib = box(CAV_X0, 3.0, FLOOR, 1.0, 20.0, 12.0)

    # ---- internal shelf: separates the battery bay from the electronics ----
    # Starts at y = SHELF_Y0 so it clears the speaker cavity (which needs the
    # full front depth) and runs to the back opening.
    shelf = box(CAV_X0, SHELF_Y0, SHELF_Z, CAV_X1 - CAV_X0,
                SHELF_Y1 - SHELF_Y0, SHELF_T)

    # ---- screw bosses for the back plate ----
    # These MUST be unioned in AFTER the cavity cut. A boss added beforehand
    # sits inside the cavity box and is erased by it, leaving the back plate
    # with nothing to screw into. Each boss is anchored to the floor or the
    # top wall, and its face is flush with the back opening (y = BOX_D) so the
    # plate seats against it instead of being pulled across a gap.
    bosses = [cyl(bx, BOX_D - BOSS_D / 2.0, bz, BOSS_D, BOSS_H)
              for bx in BOSS_XS for bz in BOSS_BASE_ZS]

    body = union([body, rib, shelf, *bosses])

    # ---- pilot holes, drilled along Y from the back ----
    # The screw comes in horizontally, so these are Y-axis holes, not vertical.
    pilots = []
    for bx in BOSS_XS:
        for bz in BOSS_BASE_ZS:
            pilots.append(cyl_along_y(bx, BOX_D - PILOT_DEPTH,
                                      bz + BOSS_H / 2.0,
                                      M25_PILOT, PILOT_DEPTH + 1.5))

    # ---- mic locating recess, in the underside of the top wall ----
    # Holds the INMP441 against the acoustic port so it cannot drift off-axis.
    mic_recess = box(MIC_PX - MIC_W / 2, MIC_PY - MIC_H / 2,
                     BOX_H - TOP - MIC_RECESS, MIC_W, MIC_H, MIC_RECESS)

    body = diff(body, [*pilots, mic_recess])

    # ---- ear alignment sockets ----
    # The ears print as a separate part (they would need supports otherwise),
    # so each gets a peg that drops into a socket here. Cuts happen last so
    # they are not clipped by the cavity. Skipped entirely when WITH_EARS is
    # off — otherwise the top wall is left with two pointless holes in it.
    if WITH_EARS:
        sockets = [
            cyl(ex, EAR_CY, BOX_H - TOP - PEG_H - 0.5,
                PEG_D + 2 * PEG_CLR, TOP + PEG_H + 1.0)
            for ex in EAR_CX
        ]
        body = diff(body, sockets)

    # ---- display retention lip ----
    # The module is 4.5 mm thick and the recess is only 2.2 mm, so the module
    # is inserted from inside and rests against the window. This lip catches
    # its lower edge; the top edge is held with a dab of hot glue or tape.
    lip = box(DISP_X0 + 1.5, WALL, DISP_Z0 - 0.6, DISP_W - 3.0, 1.2, 1.4)
    body = union([body, lip])

    return body


def build_ears():
    """Two ears, printed as a separate part, glued onto the top of the body.

    Each ear carries an alignment peg below its base that drops into the
    socket cut into the body's top wall — so the ears cannot be glued on
    crooked, and the joint takes shear load rather than relying on the glue.

    Returns None when WITH_EARS is off.
    """
    if not WITH_EARS:
        return None
    parts = []
    for ex in EAR_CX:
        ear = rounded_box(ex - EAR_W / 2, EAR_CY - EAR_D / 2, 0,
                          EAR_W, EAR_D, EAR_H, EAR_R)
        parts.append(ear)
        # alignment peg, projecting below the ear base (negative Z)
        parts.append(cyl(ex, EAR_CY, -PEG_H, PEG_D, PEG_H))
    return union(parts)


def build_back() -> trimesh.Trimesh:
    """Back plate: screws onto the bosses, carries USB-C and switch cutouts."""
    plate = rounded_box(0, 0, 0, BOX_W, WALL, BOX_H, CORNER_R)
    cuts = []
    for bx in BOSS_XS:
        for bz in BOSS_BASE_ZS:
            # through the plate thickness (Y), not a vertical hole
            cuts.append(cyl_along_y(bx, -OVERLAP, bz + BOSS_H / 2.0,
                                    M25_CLR, WALL + 2 * OVERLAP))
    # USB-C and switch openings must line up with the body's
    cuts.append(box(BOX_W / 2 - 4.5, -OVERLAP, 30.0, 9.0, WALL + 2 * OVERLAP, 3.6))
    cuts.append(box(12.0, -OVERLAP, 60.0, 13.2, WALL + 2 * OVERLAP, 7.2))
    # vent slots so the battery bay breathes
    for z in (12.0, 17.0):
        cuts.append(box(16.0, -OVERLAP, z, 44.0, WALL + 2 * OVERLAP, 2.2))
    return diff(plate, cuts)


# ═══════════════════════════════════════════════════════════════════════
# Report
# ═══════════════════════════════════════════════════════════════════════
def report(name: str, mesh: trimesh.Trimesh) -> None:
    ext = mesh.extents
    print(f"  {name}")
    print(f"    watertight : {mesh.is_watertight}")
    print(f"    volume     : {mesh.volume / 1000:.2f} cm^3 "
          f"(~{mesh.volume / 1000 * 1.24:.1f} g PLA)")
    print(f"    bbox       : {ext[0]:.1f} x {ext[1]:.1f} x {ext[2]:.1f} mm")
    print(f"    triangles  : {len(mesh.faces)}")
    fits = ext[0] <= 180 and ext[1] <= 180 and ext[2] <= 180
    print(f"    A1-mini    : {'fits' if fits else 'DOES NOT FIT'} (180^3)")


def main() -> int:
    print("Building Han's AI Box enclosure...")
    print(f"Outer shell: {BOX_W:.1f} x {BOX_D:.1f} x {BOX_H:.1f} mm"
          + (f" (+{EAR_H:.0f} mm ears)" if WITH_EARS else " (no ears)") + "\n")

    body = build_body()
    back = build_back()
    ears = build_ears()

    parts = {"han_ai_box_body.stl": body,
             "han_ai_box_back.stl": back}
    if ears is not None:
        parts["han_ai_box_ears.stl"] = ears
    else:
        stale = HERE / "han_ai_box_ears.stl"
        if stale.exists():
            stale.unlink()
            print(f"  removed stale {stale.name} (WITH_EARS is off)\n")

    ok = True
    for fname, mesh in parts.items():
        report(fname, mesh)
        if not mesh.is_watertight:
            ok = False
            print("    !! NOT WATERTIGHT — slicer may misbehave")
        mesh.export(HERE / fname)
        print(f"    wrote {HERE / fname}\n")

    # preview render
    try:
        scene = trimesh.Scene()
        for i, (fname, mesh) in enumerate(parts.items()):
            m = mesh.copy()
            m.apply_translation([(i - 1) * 95.0, 0, 0])
            scene.add_geometry(m, node_name=fname)
        png = scene.save_image(resolution=[1400, 800], visible=True)
        (HERE / "han_ai_box_preview.png").write_bytes(png)
        print(f"  wrote {HERE / 'han_ai_box_preview.png'}")
    except Exception as e:  # rendering is best-effort
        print(f"  preview render skipped: {type(e).__name__}: {e}")

    print("\nRESULT:", "all parts watertight" if ok else "SOME PARTS NOT WATERTIGHT")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
