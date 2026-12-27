# Enclosure for the Pinscope Bridge v0.2

![The enclosure with its sticker, rendered from these files](preview.png)

`enclosure.py` makes the parts; `check.py board.step` checks them against the board's 3D model.
**A first print was tried on a real board: the terminal plug hit the wall under it and the lid covered
its screws. Both are changed here; this version has not been printed yet.**

| File in `out/` | |
|---|---|
| `pinscope-bridge-base` | base, 69 × 53 × 17.4 mm |
| `pinscope-bridge-base-wall` | the same with two ears for a wall (screws up to 4 mm) |
| `pinscope-bridge-lid` | flat lid without text, turned face down for printing: the names are on the sticker in `label/`, and the button has a small sticker of its own |

**Printing:** 0.2 mm layers, 3 walls, 20% infill, no supports. PLA for a try, PETG for use.
No carbon or metal filled filament: the antenna is inside.

**Screws:** 2 × M3 × 16 mm, button head (ISO 7380), from below. They cut into the lid; for heat-set
inserts set `SCREW_HOLE = 4.0`.

**Assembly:** put the board on the two pegs on the left, hook the lid under the left wall at an
angle, lower the right side, then the two screws from below.

**To change a size:** edit the numbers at the top of `enclosure.py` and run it (needs Python with
[build123d](https://github.com/gumyr/build123d)). The ones that depend on your parts: `PLUG_W`,
`PLUG_Z0` and `TOP` (the terminal plug), `UNDER` (solder tails) and `BUTTON_TOP`.

    python enclosure.py

## Order it

**Printing service** (JLC3DP or another): `pinscope-bridge-base.stl` and
`pinscope-bridge-lid.stl`, MJF nylon PA12, black. A "printing risk" warning on the lid
is about its 1.2 mm lip. On your own printer, PETG as above.

**Sticker:** `label/label-dark.pdf`, or `label/label-plain.pdf` without the Pinscope name. A graphic
overlay, 67 × 51 mm, 0.2 mm PET, printed on the back, 3M 468MP adhesive. Tell the shop: the pink lines
are cut lines and are not printed; RESET is a separate small label inside the opening; the circle
next to STATUS is a window for the light, with no ink, no white layer and no cut. First print
`label/print-1-1.pdf` on paper at 100% and lay it on the lid.

`label/render.sh` makes these files again from `label/label.py` (needs Python and Chrome).
