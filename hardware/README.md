# Pinscope Bridge v0.2: board

KiCad 10 project, 64 x 48 mm, two layers, routed by hand. Pinout, wiring, power, bill of materials
and known limitations are in the hardware guide, `../docs/index.html`
([read it online](https://pinscope-dev.github.io/pinscope-bridge/)). Files to order from are in
`production/`.

## Design notes (changes from v0.1)
- **J4**: 8-pin pluggable terminal block, 3.81 mm pitch (Phoenix MC 1,5/8-G-3,81 footprint;
  15EDGRC-3.81-08P + 15EDGK-3.81-08P plug, or any compatible), wired in parallel with the 2.54 mm header J2. Same pinout:
  GND, 5V, PWR, TX, RX, RST, BOOT, 3V3. PWR (was EN in v0.1) switches the target's power
  through a relay or MOSFET; renamed so nobody takes it for an ESP32 EN/reset pin.
- **ESD**: U5 SRV05-4 on TX, RX, RST, BOOT (VP left open on purpose, see the schematic note);
  D4 ESD5Z5.0 on PWR; U4 USBLC6-2SC6 on USB D+, D- and VBUS.
- **5 V in from the target**: F2 PTC 0.5 A, then D5 SMAJ5.0A TVS, then D2.
- **3V3 out to the target**: F1 PTC 0.35 A, so a short on the cable cannot pull the board down.
- **3.3 V or 5 V logic**: SW2 (MSK12C02 slide switch, "3V3 / 5V" on silkscreen) picks VIO.
  Three SN74LVC1T45 (U6 TX, U7 RX, U8 PWR) translate between the module (3.3 V) and VIO, before
  the 220 R resistors. RST and BOOT stay open drain (2N7002), fine at either voltage.
  5 V position gives VIO = +5V rail after the Schottky diodes (about 4.6 V), above the 3.5 V
  high threshold of a 5 V CMOS input.
- **J3** spare GPIO on IO1 / IO0 (as in the final v0.1 schematic).
- **TP1-TP3** on the back: UART0 TX0, RX0 and GND of our own ESP32, for its boot log and
  console when USB does not answer.
- Schottky diodes named for what fits SOD-123: B5819W (v0.1 said SS14, an SMA part).
- Board 64 x 48 mm, four M3 holes in the corners. The module's antenna sits over a 6.4 x 20 mm
  cutout in the left edge: no board and no copper under it.
- LCSC part numbers on every SMD part (field "LCSC"), for JLCPCB assembly.

## Licence

Copyright 2026 Pinscope. Source location: https://github.com/pinscope-dev/pinscope-bridge

This source describes open hardware and is licensed under the CERN-OHL-S v2. You may redistribute and
modify it and make products using it under the terms of the CERN-OHL-S v2
(https://ohwr.org/cern_ohl_s_v2.txt). It is distributed WITHOUT ANY EXPRESS OR IMPLIED WARRANTY,
including of merchantability, satisfactory quality and fitness for a particular purpose. As per
CERN-OHL-S v2 section 4, should you produce hardware based on this source, you must keep the source
location visible on the product, its packaging or its documentation. The same goes for `../enclosure/`.

The name Pinscope and the logo are not licensed: a board you sell carries your own name.
