# Pinscope Bridge v0.2: production files

Board: 64 x 48 mm, 2 layers, 1.6 mm FR-4, 1 oz copper.
Generated with KiCad 10 from the KiCad project in `../` on 2026-12-11.
DRC: 0 errors, 0 unconnected; 4 silkscreen-clipped-by-edge warnings (module outline over the
antenna cutout and the USB-C outline over the board edge; the fab clips them, harmless).

## Files

| File | For |
|---|---|
| `pinscope-bridge-v0.2-gerbers.zip` | the PCB order: Gerbers (9 layers) + Excellon drill + drill map |
| `pinscope-bridge-v0.2-BOM-JLCPCB.csv` | assembly: parts with LCSC numbers (Comment, Designator, Footprint, LCSC Part #) |
| `pinscope-bridge-v0.2-CPL-JLCPCB.csv` | assembly: placement (Designator, Mid X, Mid Y, Layer, Rotation), top side, 44 parts |
| `pinscope-bridge-v0.2-schematic.pdf` | schematic |
| `pinscope-bridge-v0.2-assembly-top.pdf` | assembly drawing, top (fab + silkscreen layers) |
| `pinscope-bridge-v0.2.step` | 3D model, for an enclosure |
| `render-top.png`, `render-bottom.png` | pictures of the routed board |
| `bom-full.csv`, `positions-kicad-all.csv` | full BOM and all positions as KiCad exports them |
| `drc-report.txt` | the DRC run these files were made after |


## JLCPCB order

PCB: upload the Gerber zip. Layers 2, thickness 1.6 mm, **solder mask Black**, silkscreen White,
surface finish HASL lead-free (or ENIG), 1 oz copper. No location for the order number is set on
the board: either pay for "Remove Order Number" or let JLCPCB print it where it chooses.

Assembly: PCBA, top side, Economic. Upload the BOM and CPL. Then, in the parts placement preview,
check every part's orientation before paying. The rotations are KiCad's; JLCPCB's library often
differs by 90 or 180 degrees (with our order U2, U4 and U5 were turned by 90) for SOT-23, SOT-23-5/6, SOD-123/523, SMA, the WS2812B and the USB-C.
Pin 1 marks: U2, U4-U8 (dot), U3 (cut corner), D1-D5 (cathode bar).

Parts changed for stock on 11 Dec 2026 (LCSC); the schematic has them:
- U3 WS2812B: C2761795 (WS2812B-B/T, not available) -> **C114586** (WS2812B-B/W, same 5050 footprint).
- U4 USBLC6-2SC6: C7519 (ST, 25 left) -> **C2687116** (UMW, same pinout).
- R11: 330 ohm C23138 (no LCSC stock) -> **220 ohm C22962**, the same part as R6, R7, R10 (series
  resistor on the LED data line; either value works).

## Hand-soldered (not in the assembly BOM)

| Ref | Part | LCSC |
|---|---|---|
| J4 | 8-pin pluggable terminal block, 3.81 mm, board side (MAX MX15EDGRC-3.81-08P) | C5188163 |
| J4 plug | matching screw plug (MAX MX15EDGK-3.81-08P) | C5188117 |
| J2 | 1 x 8 pin header, 2.54 mm | any |
| J3 | 1 x 4 pin header, 2.54 mm (optional) | any |

Check the J4 header's datasheet against the footprint (Phoenix MC 1,5/8-G-3.81 compatible) before
ordering a quantity.
