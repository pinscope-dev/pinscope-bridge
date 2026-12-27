# A bridge from a plain ESP32-C3 board

The bridge firmware on a Seeed XIAO ESP32C3 or another ESP32-C3 board with 4 MB of flash and a
native USB port. No soldering beyond the pin headers.

**3.3 V only.** The pins go straight to the ESP32-C3, which is not 5 V tolerant. A 5 V Arduino,
RS-232 or RS-485 on these pins can destroy it: use a level shifter or converter, or the Bridge
board. There is no protection on the wires either, so keep them short.

## Flash

The short way: [pinscope.dev/bridge/install](https://pinscope.dev/bridge/install) in Chrome or Edge
writes the firmware over USB, with nothing to install on the computer.

Or build it yourself. With ESP-IDF 5.3 or newer, from `firmware/`:

```sh
idf.py -B build-c3 -D SDKCONFIG=build-c3/sdkconfig \
  -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.xiao-usb" build flash
```

If the board does not show up on USB: hold BOOT, plug it in, release BOOT.
On the XIAO, connect the small antenna first; Wi-Fi hardly works without it.

## Wire

| ESP32-C3 | XIAO | Bridge | Your device |
|---|---|---|---|
| GND | GND | GND | GND |
| GPIO4 | D2 | TX | RX |
| GPIO5 | D3 | RX | TX |
| GPIO6 | D4 | RST, optional | reset (NRST, EN) |
| GPIO7 | D5 | BOOT, optional | boot pin, active low (GPIO0 on an ESP32) |
| GPIO3 | D1 | PWR, optional | input of a relay or MOSFET board |
| GPIO10 | D10 | status LED, optional | DIN of a WS2812 |

GND, TX and RX are enough to read and send. RST and BOOT only pull low; they are never driven
high. The board's own BOOT button (GPIO9) is the bridge's button: a short press resets the
device, 1.5 s opens the setup hotspot, 10 s erases all settings.

## Set up

1. Power the board. It opens the Wi-Fi network **Pinscope-Bridge-XXXX**.
2. Join it with a phone. The setup page opens by itself, or go to `http://192.168.4.1`.
3. Choose your Wi-Fi. The Pinscope project key is optional: without it the page is at
   `http://bridge-xxxx.local` on your network, with it also in your Pinscope dashboard.

## Check it without a device

Join GPIO4 and GPIO5 with a wire and send something from the page: it comes back in the terminal.
