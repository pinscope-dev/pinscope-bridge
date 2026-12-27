#!/bin/sh
# Flashes a Pinscope Bridge over USB and prints its MAC (write it on the board's label).
#   tools/flash.sh              build if needed, flash the first /dev/cu.usbmodem*, then show the log
#   tools/flash.sh --release    also write release/pinscope-bridge-<version>.bin (one file, offset 0)
#   tools/flash.sh --erase      wipe the flash first (settings, Wi-Fi and Pinscope key gone)
#   tools/flash.sh --xiao       plain ESP32-C3 board, log on USB (build-xiao/); --erase may follow
#   tools/flash.sh --xiao-usb   plain ESP32-C3 board, USB as on the Bridge (setup from pinscope.dev), no log
# A board that does not show up: hold BOOT, plug USB in, release BOOT, run again.
set -e
cd "$(dirname "$0")/.."
IDF=tools/idf.sh
ESPTOOL="$PWD/tools/idf.sh --python -m esptool --chip esp32c3"
B=build
if [ "$1" = "--xiao-usb" ]; then
  shift
  B=build-xiao-usb
  IDF="$IDF -B build-xiao-usb -D SDKCONFIG=build-xiao-usb/sdkconfig -D SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.xiao-usb"
elif [ "$1" = "--xiao" ]; then
  shift
  B=build-xiao
  IDF="$IDF -B build-xiao -D SDKCONFIG=build-xiao/sdkconfig -D SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.xiao"
fi
VER=$(sed -n 's/.*PROJECT_VER "\(.*\)".*/\1/p' CMakeLists.txt)
$IDF build >/dev/null || $IDF build
if [ "$1" = "--release" ]; then
  mkdir -p release
  (cd build && $ESPTOOL merge_bin -o ../release/pinscope-bridge-$VER.bin $(cat flash_args | tr '\n' ' '))
  shasum -a 256 release/pinscope-bridge-$VER.bin
  exit 0
fi
PORT=$(ls /dev/cu.usbmodem* 2>/dev/null | head -1)
[ -n "$PORT" ] || { echo "No board on USB (/dev/cu.usbmodem*). Hold BOOT, plug in, release BOOT."; exit 1; }
echo "Board on $PORT"
$ESPTOOL -p "$PORT" read_mac | grep -m1 MAC
[ "$1" = "--erase" ] && $ESPTOOL -p "$PORT" erase_flash
(cd $B && $ESPTOOL -p "$PORT" -b 921600 write_flash $(cat flash_args | tr '\n' ' '))
echo "Flashed firmware $VER. Log follows (Ctrl+] to quit):"
exec $IDF -p "$PORT" monitor
