# Pinscope Bridge

The serial port of any device, in a browser. Wire the bridge to a device's UART and read its
output live, send commands, reset it and switch its power, from a page on your own network or,
through [Pinscope](https://pinscope.dev), from anywhere.

![The board and its enclosure, rendered from the design files](docs/img/bridge.jpg)

**[Install it on an ESP32-C3 from the browser](https://pinscope.dev/bridge/install)** · [Hardware guide](https://pinscope-dev.github.io/pinscope-bridge/) · [About the Bridge](https://pinscope.dev/bridge)

It is for devices that cannot do this themselves: a Linux board's console, an STM32, nRF or
RP2040 board, a 5 V Arduino, a machine with RS-232 or RS-485 (through a converter). The device's
own firmware does not change.

The Bridge is made for use with Pinscope: a free account puts its page and its log within reach from
anywhere. On your own network it also works without one.

## Two ways to build one

| | A plain ESP32-C3 board | The Bridge board |
|---|---|---|
| What you need | a Seeed XIAO ESP32C3 or similar, and wires | the board from `hardware/`, assembled |
| Logic level | 3.3 V only | 3.3 V or 5 V, with a switch |
| Protection on the wires | none | ESD, fuses, surge |
| Terminals, enclosure | no | yes |
| Start here | [docs/esp32-c3-board.md](docs/esp32-c3-board.md) | the [hardware guide](https://pinscope-dev.github.io/pinscope-bridge/), then [ordering](hardware/production/README.md) |

## What it does

- Live terminal with timestamps, search, ANSI colours, a hex view and a `.log` download.
- Sends text, raw bytes or single keys (Linux consoles, U-Boot, menus).
- Reset, bootloader and power control, for the lines you wired.
- Finds the baud rate.
- Works on your network or over its own hotspot, with no account.
- With a free Pinscope project key: the same page from anywhere behind your login, the lines kept
  in a searchable log, and an alert when the device goes quiet. No port forwarding.

## What is here

| Folder | |
|---|---|
| `firmware/` | ESP-IDF firmware for the ESP32-C3 |
| `hardware/` | KiCad 10 project; `hardware/production/` has the Gerbers, BOM and placement for JLCPCB |
| `enclosure/` | 3D printed enclosure: STL, STEP and the Python source; `enclosure/label/` has the sticker, as PDF and SVG |
| `docs/` | hardware guide, wiring, quick start card |

## Status

Prototype, board revision 0.2, firmware 0.4.7. Measured on the first board: Wi-Fi, the page,
Pinscope, TX and RX at both logic levels, the RST, BOOT and PWR signals, and an ESP32-S3 board as
the target. The browser install was tried on a XIAO ESP32C3. Not tested yet: entering a target's ROM bootloader, PWR with a real load, and a print
of the current enclosure. Read [Known limitations](https://pinscope-dev.github.io/pinscope-bridge/#limits)
before you order boards. The board is not for sale at the moment.

## Safety

Low voltage only: below 30 V, never the mains. The bridge's ground joins the device's ground and,
through USB, the computer's. Anyone who can open the bridge's page can reset or switch off the
device: set a PIN in Settings if others share the network.

The board is a design for you to build, not a certified product. If you sell boards or devices
with it, the approvals in your country (CE, FCC and so on) are yours to get.

## Licence

- `firmware/` and everything not listed below: [Apache 2.0](LICENSE).
- `hardware/` and `enclosure/`: open hardware, [CERN-OHL-S-2.0](hardware/LICENSE). Build it and change
  it freely. If you pass on or sell boards or enclosures made from it, publish your design files, with
  your changes, under the same licence.
- The firmware build downloads the Pinscope device component, which has
  [its own licence](https://github.com/pinscope-dev/pinscope-esp): free, and only for connecting to
  the Pinscope service. Without a project key it stays idle.
- IBM Plex fonts: SIL Open Font License 1.1.
- The name Pinscope and the logo are not part of these licences. Boards you make and sell need
  your own name: take the logo and "PINSCOPE" off the silkscreen and use the sticker without them,
  `enclosure/label/label-plain.pdf`. "Works with Pinscope" is fine.

Questions and problems: open an issue, or hello@pinscope.dev.
