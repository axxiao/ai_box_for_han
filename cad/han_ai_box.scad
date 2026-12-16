// ═══════════════════════════════════════════════════════════════════════
// Han's AI Box — enclosure  (OpenSCAD mirror)
// ═══════════════════════════════════════════════════════════════════════
// Rabbit-shaped voice assistant for a child.
//
// Stack: single 18650 (bottom) → power boards → ESP32-C3 Super Mini +
//        1.69" 240x280 touch display (front) + INMP441 mic (top) + 8002A amp
//
// SOURCE OF TRUTH IS cad/build_enclosure.py. This file mirrors it for editing
// in OpenSCAD / the FreeCAD OpenSCAD workbench. If you change a dimension
// here, change it there too and re-run cad/verify.py.
//
// Printing (Bambu A1 mini, 180^3 — both parts fit):
//   han_ai_box_body  — print BACK FACE DOWN, no supports needed. 59 g PLA
//   han_ai_box_back  — print flat, 18 g
//   0.2 mm layers, 3 walls, 15% gyroid. The 8002A gets warm: do NOT go below
//   3 walls, and leave the side vents clear.
//
// To export the parts separately, set PART below and press F6.
// ═══════════════════════════════════════════════════════════════════════

PART = "body";   // "body" | "back" | "ears" | "all"

// ═══════════════════════════════════════════════════════════════════════
// EDIT THESE — component dimensions (measure your actual parts!)
// ═══════════════════════════════════════════════════════════════════════
CELL_D      = 18.6;      // 18650 diameter + wrap
CELL_L      = 69.5;      // 18650 length (protected cell)

DISP_W      = 33.13;     // Waveshare 1.69" module width
DISP_H      = 41.13;     // Waveshare 1.69" module height
DISP_T      = 4.5;       // module thickness incl. glass + connector
DISP_ACT_W  = 27.972;    // visible active area width
DISP_ACT_H  = 32.634;    // visible active area height

SPK_D       = 28.0;      // speaker driver diameter

// ═══════════════════════════════════════════════════════════════════════
// EDIT THESE — shell / build parameters
// ═══════════════════════════════════════════════════════════════════════
WALL        = 2.4;       // side wall thickness
FLOOR       = 2.0;       // floor thickness
TOP         = 2.4;       // top wall thickness
CORNER_R    = 8.0;       // outer corner radius
OVERLAP     = 0.05;      // difference() epsilon

BOX_W       = 76.0;      // outer width  (clears CELL_L)
BOX_D       = 48.0;      // outer depth
BOX_H       = 86.0;      // outer height

M25_CLR     = 2.8;       // M2.5 screw clearance through the back plate
M25_PILOT   = 2.2;       // M2.5 self-tapping pilot in a boss
BOSS_D      = 7.0;       // screw boss diameter
BOSS_H      = 6.0;       // boss length
PILOT_DEPTH = 5.0;       // how far the screw bites into the boss

MIC_PORT_D  = 4.0;       // microphone acoustic port
MIC_RECESS  = 2.0;       // depth of the mic locating recess in the top wall
SPK_HOLE_D  = 2.5;       // speaker grille hole
SPK_PITCH   = 4.6;       // grille hole pitch

// internal shelf dividing the battery bay from the electronics deck
SHELF_Y0    = 8.5;       // must clear the speaker cavity (speaker ends at y=7.4)
SHELF_Y1    = 48.0;
SHELF_Z     = 22.0;
SHELF_T     = 2.0;

EAR_W       = 15.0;
EAR_D       = 10.0;
EAR_H       = 22.0;
EAR_R       = 4.0;
EAR_SPACING = 13.0;      // gap between the inner edges of the two ears

// Han is 10 — the cutesy rabbit ears are out. Set true to restore them; the
// alignment pegs and the sockets in the top wall come back with it.
WITH_EARS   = false;
PEG_D       = 6.0;       // ear alignment peg
PEG_H       = 4.0;
PEG_CLR     = 0.25;

SEG         = 48;        // cylinder segments

// ═══════════════════════════════════════════════════════════════════════
// Derived — do not edit
// ═══════════════════════════════════════════════════════════════════════
CAV_X0 = WALL;              CAV_X1 = BOX_W - WALL;
CAV_Y0 = WALL;              CAV_Y1 = BOX_D;        // open at the back
CAV_Z0 = FLOOR;             CAV_Z1 = BOX_H - TOP;

DISP_X0 = (BOX_W - DISP_W) / 2;
DISP_Z0 = BOX_H - TOP - 4.0 - DISP_H;

SPK_CX = BOX_W / 2;
SPK_CZ = 22.0;

MIC_PX = 25.0;              // top wall, front-left: max distance from the
MIC_PY = 26.0;              // speaker, so the mic does not hear the speaker

EAR_CX1 = BOX_W/2 - EAR_SPACING - EAR_W/2;
EAR_CX2 = BOX_W/2 + EAR_SPACING + EAR_W/2;
EAR_CY  = BOX_D / 2;

BOSS_XS     = [6.0, BOX_W - 6.0];
// Bosses are anchored to the floor and the top wall. A boss floating in the
// middle of the cavity would simply be erased by the cavity cut.
BOSS_BASE_ZS = [FLOOR, BOX_H - TOP - BOSS_H];

// ═══════════════════════════════════════════════════════════════════════
// Helpers
// ═══════════════════════════════════════════════════════════════════════
module box(x0, y0, z0, dx, dy, dz) {
    translate([x0, y0, z0]) cube([dx, dy, dz]);
}

module cyl_z(cx, cy, z0, d, h) {
    translate([cx, cy, z0]) cylinder(d=d, h=h, $fn=SEG);
}

module cyl_y(cx, y0, cz, d, h) {
    translate([cx, y0, cz]) rotate([-90, 0, 0]) cylinder(d=d, h=h, $fn=SEG);
}

// Box with rounded vertical edges (rounded in XY, square in Z)
module rounded_box(x0, y0, z0, dx, dy, dz, r) {
    hull() {
        for (cx = [x0 + r, x0 + dx - r])
            for (cy = [y0 + r, y0 + dy - r])
                translate([cx, cy, z0]) cylinder(r=r, h=dz, $fn=SEG);
    }
}

// ═══════════════════════════════════════════════════════════════════════
// Body
// ═══════════════════════════════════════════════════════════════════════
module speaker_grille() {
    cyl_y(SPK_CX, -OVERLAP, SPK_CZ, SPK_HOLE_D, WALL + 2*OVERLAP);
    ring_r = SPK_D/2 - 2.0;
    for (ring = [1 : 3]) {
        rr = ring * SPK_PITCH;
        if (rr <= ring_r) {
            n = 6 * ring;
            for (i = [0 : n - 1]) {
                a = 360 * i / n + (ring % 2 == 1 ? 17.2 : 0);
                cyl_y(SPK_CX + rr*cos(a), -OVERLAP, SPK_CZ + rr*sin(a),
                      SPK_HOLE_D, WALL + 2*OVERLAP);
            }
        }
    }
}

// The shell with the cavity and every through-feature cut out of it. Kept as
// its own module so that the additions in body() happen AFTER this cut.
module shell_cut() {
    difference() {
        rounded_box(0, 0, 0, BOX_W, BOX_D, BOX_H, CORNER_R);

        // ---- main cavity, open at the back ----
        box(CAV_X0, CAV_Y0, CAV_Z0,
            CAV_X1 - CAV_X0, CAV_Y1 - CAV_Y0 + OVERLAP, CAV_Z1 - CAV_Z0);

        // ---- display: through-window + inner recess ----
        act_x0 = BOX_W/2 - DISP_ACT_W/2;
        act_z0 = DISP_Z0 + (DISP_H - DISP_ACT_H)/2;
        box(act_x0, -OVERLAP, act_z0,
            DISP_ACT_W, WALL + 2*OVERLAP, DISP_ACT_H);
        box(DISP_X0 - 0.6, WALL, DISP_Z0 - 0.6,
            DISP_W + 1.2, 2.2, DISP_H + 1.2);

        // ---- speaker grille ----
        speaker_grille();

        // ---- microphone port, top wall ----
        cyl_z(MIC_PX, MIC_PY, BOX_H - TOP - OVERLAP,
              MIC_PORT_D, TOP + 2*OVERLAP);

        // ---- side vents ----
        for (z = [34.0, 42.0, 50.0, 58.0]) {
            box(-OVERLAP, 14.0, z, WALL + 2*OVERLAP, 20.0, 2.6);
            box(BOX_W - WALL - OVERLAP, 14.0, z, WALL + 2*OVERLAP, 20.0, 2.6);
        }
    }
}

module body() {
    difference() {
        union() {
            shell_cut();

            // ---- battery end-stop rib ----
            box(CAV_X0, 3.0, FLOOR, 1.0, 20.0, 12.0);

            // ---- internal shelf: separates the battery bay from the
            // electronics deck. Starts at SHELF_Y0 so it clears the speaker
            // cavity, which needs the full front depth ----
            box(CAV_X0, SHELF_Y0, SHELF_Z,
                CAV_X1 - CAV_X0, SHELF_Y1 - SHELF_Y0, SHELF_T);

            // ---- screw bosses for the back plate ----
            // Added HERE, after the cavity cut. A boss unioned in before it
            // sits inside the cavity box and is erased by it, leaving the back
            // plate with nothing to screw into. Anchored to the floor and the
            // top wall, and flush with the back opening so the plate seats on
            // it rather than being pulled across a gap.
            for (bx = BOSS_XS) for (bz = BOSS_BASE_ZS)
                cyl_z(bx, BOX_D - BOSS_D/2, bz, BOSS_D, BOSS_H);

            // ---- display retention lip (catches the module's lower edge) ----
            box(DISP_X0 + 1.5, WALL, DISP_Z0 - 0.6, DISP_W - 3.0, 1.2, 1.4);
        }

        // ---- screw pilot holes, drilled along Y from the back ----
        // The screw comes in horizontally, so these are Y-axis holes.
        for (bx = BOSS_XS) for (bz = BOSS_BASE_ZS)
            cyl_y(bx, BOX_D - PILOT_DEPTH, bz + BOSS_H/2,
                  M25_PILOT, PILOT_DEPTH + 1.5);

        // ---- mic locating recess, in the underside of the top wall ----
        box(MIC_PX - 20.0/2, MIC_PY - 15.0/2,
            BOX_H - TOP - MIC_RECESS, 20.0, 15.0, MIC_RECESS);

        // ---- ear sockets (only when the ears are enabled) ----
        if (WITH_EARS)
            for (ex = [EAR_CX1, EAR_CX2])
                cyl_z(ex, EAR_CY, BOX_H - TOP - PEG_H - 0.5,
                      PEG_D + 2*PEG_CLR, TOP + PEG_H + 1.0);
    }
}

// ═══════════════════════════════════════════════════════════════════════
// Back plate
// ═══════════════════════════════════════════════════════════════════════
module back_plate() {
    difference() {
        rounded_box(0, 0, 0, BOX_W, WALL, BOX_H, CORNER_R);

        for (bx = BOSS_XS) for (bz = BOSS_BASE_ZS)
            cyl_y(bx, -OVERLAP, bz + BOSS_H/2, M25_CLR, WALL + 2*OVERLAP);

        // USB-C opening (align with the TP4056 connector)
        box(BOX_W/2 - 4.5, -OVERLAP, 30.0, 9.0, WALL + 2*OVERLAP, 3.6);
        // power switch opening
        box(12.0, -OVERLAP, 60.0, 13.2, WALL + 2*OVERLAP, 7.2);
        // battery bay vents
        for (z = [12.0, 17.0])
            box(16.0, -OVERLAP, z, 44.0, WALL + 2*OVERLAP, 2.2);
    }
}

// ═══════════════════════════════════════════════════════════════════════
// Ears (separate part, glued on; pegs drop into the body sockets)
// ═══════════════════════════════════════════════════════════════════════
module ears() {
    for (ex = [EAR_CX1, EAR_CX2]) {
        rounded_box(ex - EAR_W/2, EAR_CY - EAR_D/2, 0,
                    EAR_W, EAR_D, EAR_H, EAR_R);
        cyl_z(ex, EAR_CY, -PEG_H, PEG_D, PEG_H);
    }
}

// ═══════════════════════════════════════════════════════════════════════
// Render
// ═══════════════════════════════════════════════════════════════════════
echo(str("Body: ", BOX_W, " x ", BOX_D, " x ", BOX_H, " mm (+", EAR_H, " ears)"));

if (PART == "body")      body();
else if (PART == "back") back_plate();
else if (PART == "ears") ears();
else {
    body();
    translate([0, BOX_D, 0]) back_plate();
    if (WITH_EARS) translate([0, 0, BOX_H]) ears();
}
