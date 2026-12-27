# Pinscope Bridge firmware

Firmware for the Pinscope Bridge board (ESP32-C3). It puts the serial port of
any device in the browser: on the local network, over the bridge's own
hotspot, or from anywhere through Pinscope.

## What it does

- **Terminal in the browser.** Live output with the time of every line, ANSI
  colours, errors and warnings marked, search and "only matches", hex view,
  pause, download as `.log`. The last 24 KB are kept on the bridge, so the
  history is there when the page opens.
- **Sending.** A command line with history (↑ ↓), line ending of your choice,
  `\x03`-style escapes and `hex: 01 02 ff` for raw bytes, a Ctrl+C button, and a
  keyboard mode where every key goes to the target (Linux consoles, U-Boot,
  menus).
- **Target control.** Power on and off (PWR), reset, reset into the
  bootloader (BOOT low through a reset), power cycle, hold in reset.
- **Baud rate detection.** Listens at 14 common rates and picks the one that
  reads as text. If the target is quiet, it resets it to catch the boot text.
- **Macros.** Buttons for commands you send often, stored on the bridge and
  shared by everyone who opens it.
- **Watch.** Mark lines that contain a word ("Guru Meditation", "panic") and
  get a browser notification, also with the tab in the background.
- **Several viewers.** Everyone sees the same output, what others send, and an
  activity list of who reset or switched what.
- **USB.** Plugged into a computer, the bridge is also a plain USB serial
  adapter to the target (Settings, "Target's serial on USB too").
- **Pinscope.** With a project key the page is reachable from anywhere at its
  own HTTPS address behind your login, the target's lines land in the
  dashboard log with history and search, and the dashboard charts
  `target_rx_bps`, `target_lines_per_min`, `target_power` and
  `target_silent_s` (for an alert when the target goes quiet). Firmware
  updates from the dashboard.
- **PIN.** Optional. Without it a share link or the local network can watch
  but not send, reset or switch power. Five wrong tries lock it for 30 s.

## First start

1. Power the bridge. The LED breathes blue: it opened the hotspot
   **Pinscope-Bridge-XXXX**.
2. Join it with a phone or laptop. The setup page opens by itself (or go to
   http://192.168.4.1).
3. Pick your Wi-Fi network, give it a name and, if you like, the Pinscope
   project key. It restarts and joins the network.
4. Open http://bridge-xxxx.local on the same network, or the device in the
   Pinscope dashboard.

"Use it over the hotspot" skips the network: the whole page works over the
hotspot, for a quick look in the field.

## LED and button

| LED | Meaning |
|---|---|
| green, steady | everything works |
| white, breathing | connecting: Wi-Fi, then Pinscope |
| blue, breathing | waiting for you: the setup hotspot is open |

| Button (IO9) | |
|---|---|
| short press | reset the target |
| hold 1.5 s (LED blue) | open the setup hotspot for 15 minutes |
| hold 10 s (LED blinks red from 7 s) | erase all settings and restart |

## Pins (board v0.2)

| IO | |
|---|---|
| IO4 / IO5 | TX / RX to the target, through the level translators |
| IO3 | PWR, for a relay or MOSFET; on = high by default (Settings) |
| IO6 | RST: high pulls the target's reset low (open drain) |
| IO7 | BOOT: high pulls the target's boot pin low (open drain) |
| IO0, IO1 | spare GPIO on J3: input or output from the page |
| IO10 | status LED (WS2812) |
| IO20 / IO21 | UART0 on the test pads: the bridge's own log, 115200 |
| IO18 / IO19 | USB |

## Build and flash

ESP-IDF 5.3 or newer, target esp32c3. Dependencies (Pinscope SDK, led_strip,
mdns) come from the ESP Component Registry.

```sh
idf.py set-target esp32c3
idf.py build flash -p /dev/cu.usbmodem*
```

`tools/idf.sh` runs idf.py with an ESP-IDF 6.1 in `~/.espressif`, without `export.sh`;
set `IDF_PATH` and `IDF_TOOLS_PATH` for another one.

**A plain ESP32-C3 board** (Seeed XIAO ESP32C3 and others, 4 MB of flash) instead of the
Bridge: `tools/flash.sh --xiao-usb`. Wiring: `docs/esp32-c3-board.md`.

Optional build-time defaults (menuconfig, "Pinscope Bridge"): Wi-Fi network,
password and project key, for flashing a batch that starts already set up.

## Working on the page without a board

```sh
npm i ws        # once
node tools/mock-bridge.mjs     # http://localhost:8098
```

The mock serves `main/web/index.html` with the same API and WebSocket as the
firmware and a made-up ESP32 target that boots, logs and answers `help`,
`version`, `heap`, `status`, `restart`.

## API

| | |
|---|---|
| `GET /api/state` | settings, status, recent activity |
| `POST /api/settings` | any settings field, JSON |
| `POST /api/action` | `{"do": "reset" \| "boot" \| "power_on" \| "power_off" \| "power_cycle" \| "hold" \| "release" \| "detect" \| "restart" \| "hotspot"}` |
| `POST /api/send` | raw bytes to the target |
| `GET /api/scan`, `POST /api/wifi` | networks nearby; save network, key, name and restart |
| `GET` / `POST /api/macros` | the shared macro buttons |
| `WS /ws` | binary out: records `[u32 ms][u16 len, bit 15 = sent][bytes]`; binary in: bytes to send; text: JSON events |

With a PIN set, send it as `X-Bridge-Pin` (HTTP) or `{"auth": "…"}` (WebSocket).

## Status

Version 0.4.7. On board v0.2, measured: Wi-Fi, the page, the `.local` name, Pinscope, the LED and
the button; TX and RX in a loop (every byte value, 9600 to 921600 baud, LOGIC on 3V3 and 5V);
RST, BOOT and PWR signals; an ESP32-S3 board as the target device. Not tested yet: entering a
target's ROM bootloader, and PWR with a real load.

## Licence

Apache 2.0 for the code in this folder. The build also downloads the Pinscope device component,
which has its own licence: free to use, and only for connecting to the Pinscope service. Without
a project key it stays idle, and the bridge works on your own network alone.
