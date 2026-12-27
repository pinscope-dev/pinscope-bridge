"""Checks the enclosure against the board's 3D model: check.py board.step"""
import sys, trimesh
from build123d import *
from enclosure import *
base, wall, lid = make_base(), make_base(True), make_lid()
b = import_step(sys.argv[1])
parts = b.children[0].children if len(b.children) == 1 else b.children
def vol(x):
    return sum(s.volume for s in x.solids()) if x else 0
bad = 0
def rep(what, v, lim=0.05):
    global bad
    bad += v > lim
    print(f"{'ok  ' if v <= lim else 'HIT '} {what}: {v:.2f} mm3")
rep('base / lid', vol(base & lid))
for c in parts:
    for s in c.solids():
        for n, e in (('base', base), ('lid', lid)):
            v = vol(s & e)
            if v > 0.05: rep(f'{c.label} / {n}', v)
print('parts checked:', len(parts))
# things that must pass: J4 plug, USB plug, screws
plug = box(J4_X - 31.1 / 2, J4_X + 31.1 / 2, -BH - 14, -47.3, -3.2, 10.6)
driver = box(J4_X - 31.1 / 2, J4_X + 31.1 / 2, -BH - 14, -47.5, 5, 40)      # straight down on the plug's screws
usb = Pos(BW + 10, USB_Y, USB_Z) * Rot(0, 90, 0) * extrude(RectangleRounded(6.5, 12, 1.5), 10, both=True)
for n, e in (('base', base), ('lid', lid)):
    rep(f'J4 plug / {n}', vol(plug & e)); rep(f'USB plug 12 x 6.5 / {n}', vol(usb & e))
rep('Dupont 1x8 on J2 / lid', vol(box(J2_X - 10.5, J2_X + 10.5, J2_Y - 1.35, J2_Y + 1.35, 4.2, 30) & lid))
rep('Dupont 1x4 on J3 / lid', vol(box(J3_X - 1.35, J3_X + 1.35, J3_Y - 5.4, J3_Y + 5.4, 4.2, 30) & lid))
rep('screwdriver over the J4 plug / lid', vol(driver & lid))
for n in SCREWS:
    p = HOLES[n]                             # M3 x 16 from below: free in the base, 0.2 mm of thread in the lid, closed on top
    rep(f'screw {n} / base', vol((cyl(p, 3.0, ZB, 0) + cyl(p, 5.7, ZB, ZB + 1.65)) & base))
    rep(f'screw {n} tip / lid', vol(cyl(p, SCREW_HOLE - 0.1, 0, ZB + HEAD + 16) & lid))
sw = [c for c in parts if 'PTS810' in c.label][0].bounding_box()
print('plunger to button: %.2f mm' % (BUTTON_TOP + 0.3 - sw.max.Z))
# the hooks hold: lifting the closed lid by 1 mm must run into the wall
up = vol(base & (Pos(0, 0, 1) * lid)); print(f'lid lifted 1 mm hits the catches: {up:.2f} mm3'); bad += up < 1
# and the lid goes on: hooks first, then the right side swings down. At every angle there must be a free position.
near = box(-5, 14, -14, 5, -10, 20)          # the left end, where it can jam
bl, ll = base & near, lid & near
pcb = [s for c in parts for s in c.solids() if s.bounding_box().min.X < 14 and s.bounding_box().max.Y > -14]
dx = dz = 0
for a in (1, 2, 4, 6, 9, 12, 16, 20, 25):
    best = None
    for ddx in (0, .1, .2, .3, .5):
        for ddz in (0, .1, .2, .3, .5):
            pose = Pos(-GAP - WALL + dx + ddx, 0, TOP + dz + ddz) * Rot(0, -a, 0) * Pos(GAP + WALL, 0, -TOP) * ll
            v = vol(bl & pose)
            if best is None or v < best[0] - 1e-4: best = (v, dx + ddx, dz + ddz)
            if v < 0.005: break
        if best[0] < 0.005: break
    v, dx, dz = best
    pose = Pos(-GAP - WALL + dx, 0, TOP + dz) * Rot(0, -a, 0) * Pos(GAP + WALL, 0, -TOP) * ll
    print(f'lid tilted {a:2d} deg, moved {dx:.1f}/{dz:.1f}: base {v:.3f}, board {sum(vol(s & pose) for s in pcb):.3f} mm3'); bad += v > 0.05
for n in ('base', 'base-wall', 'lid'):
    m = trimesh.load(f'out/pinscope-bridge-{n}.stl'); print(n, 'watertight', m.is_watertight, 'bodies', m.body_count); bad += not m.is_watertight
print('PROBLEMS' if bad else 'ALL OK')
