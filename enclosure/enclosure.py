"""Pinscope Bridge v0.2 enclosure: base (with or without wall ears) and a flat lid for the sticker in label/.

Run:  python enclosure.py     writes out/*.step, *.stl
Axes: x right, y up, origin at the board's top left corner; z = 0 is the board's underside.
Everything is in millimetres. Change the numbers below and run again.
"""
import math
import os
from build123d import *

# ---- fit: change these after measuring a real board ----
GAP = 0.5            # around the board
TOP = 11.4           # inside height over z = 0 (J2/J3 pins reach 10.14)
UNDER = 4.0          # room under the board for solder tails
BUTTON_TOP = 4.10    # SW1's plunger top
PLUG_W = 32.4        # opening for the J4 screw plug (8 x 3.81 mm)
PLUG_Z0 = -4.0       # bottom of that opening: the floor (at -1.2 a real plug hit the wall by about 2 mm)
PLUG_Y = -47.4       # the lid ends here over the plug, at J4's front face: its screws stay free
SCREW_HOLE = 2.6     # 2.6: M3 cuts into plastic; 4.0: heat-set insert
HEAD = 2.0           # depth of the screw heads' recess in the base
HOOK_Z = 10.0        # top of the lid's hooks
FIT = 0.2            # lid lip to wall

# ---- board (from the KiCad file) ----
BW, BH, BT = 64.0, 48.0, 1.6
HOLES = {'H1': (3.5, -3.5), 'H2': (60.5, -3.5), 'H3': (3.5, -44.5), 'H4': (60.5, -44.5)}
SCREWS, PEGS = ('H2', 'H4'), ('H1', 'H3')   # no metal on the left: the antenna is there
USB_Y, USB_Z = -20.0, 3.2
J4_X = 31.33
SW2_X = 52.5
BTN = (54.5, -10.5)
LED = (28.5, -8.5)
J2_X, J2_Y, J3_X, J3_Y = 33.89, -32.6, 60.4, -32.41     # header centres
SLOT = 3.5           # width of the lid's slots (Dupont housings are 2.54)

WALL, FLOOR, LID, R = 2.0, 2.0, 2.0, 2.0
CX, CY = BW / 2, -BH / 2
IW, IH = BW + 2 * GAP, BH + 2 * GAP
OW, OH = IW + 2 * WALL, IH + 2 * WALL
ZB = -UNDER - FLOOR


def box(x0, x1, y0, y1, z0, z1):
    return Pos((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2) * Box(x1 - x0, y1 - y0, z1 - z0)


def cyl(xy, d, z0, z1):
    return Pos(xy[0], xy[1], (z0 + z1) / 2) * Cylinder(d / 2, z1 - z0)


def slab(w, h, r, z0, z1):
    return Pos(CX, CY, z0) * extrude(RectangleRounded(w, h, r), z1 - z0)


def make_base(ears=False):
    b = slab(OW, OH, R + GAP + WALL, ZB, TOP)
    if ears:     # two screws on top, cables leave downwards
        for x in (14, 50):
            y = GAP + WALL
            e = box(x - 6, x + 6, y - 2, y + 6, ZB, ZB + 3) + cyl((x, y + 6), 12, ZB, ZB + 3)
            b += e - cyl((x, y + 6), 4.4, ZB - 1, ZB + 4)
    b -= slab(IW, IH, R + GAP, -UNDER, TOP + 1)
    for n, p in HOLES.items():
        b += cyl(p, 7, ZB + 0.5, 0) & slab(IW + 1, IH + 1, R + GAP, ZB, 0)
        if n in PEGS:
            b += cyl(p, 2.9, -1, 1.4)
        else:
            b -= cyl(p, 3.4, ZB - 1, 1)
            b -= cyl(p, 6.2, ZB - 1, ZB + HEAD)     # M3 x 16 button head, from below, flush
    x1, y1 = BW + GAP, -BH - GAP            # inner faces: right, front
    b -= Pos(x1 + WALL / 2, USB_Y, USB_Z) * Rot(0, 90, 0) * extrude(RectangleRounded(7.6, 13, 2), WALL, both=True)
    b -= box(J4_X - PLUG_W / 2, J4_X + PLUG_W / 2, y1 - WALL - 1, y1 + 0.1, PLUG_Z0, TOP + 1)
    b -= box(SW2_X - 3, SW2_X + 3, y1 - WALL - 1, y1 + 0.1, 0.9, 4.3)            # lever
    b -= box(SW2_X - 3.6, SW2_X + 3.9, y1 - WALL - 1, y1 - 0.8, -0.6, 5.8)       # recess for a pen tip
    for y in (-8, -40):                     # catches for the lid's hooks
        b -= box(-GAP - 1.0, -GAP + 0.1, y - 4.3, y + 4.3, 8.0, HOOK_Z + 0.2)
    return b


def make_lid():
    """Flat, with nothing engraved: the names are on the sticker, and the button's tongue has a small one of its own."""
    zt = TOP + LID
    l = slab(OW, OH, R + GAP + WALL, TOP, zt)
    l = chamfer(l.faces().sort_by(Axis.Z)[-1].edges(), 0.5)
    lip = slab(IW - 2 * FIT, IH - 2 * FIT, R + GAP - FIT, TOP - 2, TOP)
    lip -= slab(IW - 2 * FIT - 2.4, IH - 2 * FIT - 2.4, 1.1, TOP - 3, TOP)
    lip -= box(J4_X - PLUG_W / 2 - 0.3, J4_X + PLUG_W / 2 + 0.3, -BH - 2, -BH + 3, TOP - 3, TOP)
    l += lip
    for y in (-8, -40):
        h = Plane.XZ * make_face(Polyline((-GAP - 0.5, HOOK_Z), (-GAP + 1.2, HOOK_Z), (-GAP + 1.2, TOP - 2.6),
                                          (-GAP + 0.3, TOP - 2.6), (-GAP - 0.5, HOOK_Z - 0.6), close=True))
        l += Pos(0, y + 4, 0) * extrude(h, 8)
        l += box(-GAP + FIT, -GAP + 1.4, y - 4, y + 4, TOP - 2.6, TOP)
    for n, p in HOLES.items():              # columns press the board on the base
        l += cyl(p, 6.4, BT + 0.1, TOP) & slab(IW - 2 * FIT, IH - 2 * FIT, R + GAP - FIT, 0, TOP)
        if n in PEGS:
            l -= cyl(p, 3.6, 0, 3)
        else:
            l -= cyl(p, SCREW_HOLE, 0, zt - 1.0)    # the screw comes from below; the top stays closed
    # button: a 1.2 mm tongue, fixed on its left end, with a plunger over SW1
    bx, by = BTN
    x0, x1, y0, y1, s = bx - 18, bx + 3.2, by - 3.2, by + 3.2, 0.6
    l -= box(x0, x1 + s, y0 - s, y1 + s, TOP - 0.1, TOP + 0.8)          # thin from inside
    l -= box(x0, x1 + s, y1, y1 + s, TOP - 1, zt + 1)
    l -= box(x0, x1 + s, y0 - s, y0, TOP - 1, zt + 1)
    l -= box(x1, x1 + s, y0 - s, y1 + s, TOP - 1, zt + 1)
    l += cyl(BTN, 3.6, BUTTON_TOP + 0.3, TOP + 1)
    # LED: a tube so the light stays under its hole; the sticker's film is the window, so any colour of plastic works
    l += cyl(LED, 8.8, 5.0, TOP)
    l -= cyl(LED, 6.4, 4.0, zt - 1.2)
    l -= cyl(LED, 4.4, 4.0, zt + 1)
    # over the plug the lid is cut back, so a screwdriver reaches the terminal screws
    l -= box(J4_X - PLUG_W / 2, J4_X + PLUG_W / 2, -BH - 5, PLUG_Y, TOP - 3, zt + 1)
    # slots for Dupont wires over J2 and J3
    for x, y, w, h in ((J2_X, J2_Y, 21.6, SLOT), (J3_X, J3_Y, SLOT, 11.4)):
        l -= box(x - w / 2, x + w / 2, y - h / 2, y + h / 2, TOP - 1, zt + 1)
    return l


if __name__ == '__main__':
    os.chdir(os.path.dirname(os.path.abspath(__file__)))
    os.makedirs('out', exist_ok=True)
    flip = Rot(180, 0, 0)                   # the lid prints face down
    for name, part, turn in (('base', make_base(), Rot()), ('base-wall', make_base(True), Rot()), ('lid', make_lid(), flip)):
        assert part.is_valid and len(part.solids()) == 1, (name, len(part.solids()))
        q = turn * part
        q = Pos(0, 0, -q.bounding_box().min.Z) * q
        q.label = f'pinscope-bridge-{name}'
        export_step(q, f'out/{q.label}.step')
        export_stl(q, f'out/{q.label}.stl', tolerance=0.02)
        bb = q.bounding_box().size
        print(f'{name:10s} {bb.X:.1f} x {bb.Y:.1f} x {bb.Z:.1f} mm, {part.volume / 1000:.1f} cm3')
