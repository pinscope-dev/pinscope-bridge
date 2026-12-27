#!/bin/sh
# Runs idf.py with the ESP-IDF 6.1 in ~/.espressif, without sourcing export.sh by hand.
#   firmware/tools/idf.sh build | flash -p /dev/cu.usbmodem* | monitor
#   firmware/tools/idf.sh --python script.py ...    the same environment's Python (has esptool, pyserial)
# Another ESP-IDF (5.3 or newer): set IDF_PATH and IDF_TOOLS_PATH first.
export IDF_PATH=${IDF_PATH:-$HOME/.espressif/v6.1/esp-idf}
export IDF_TOOLS_PATH=${IDF_TOOLS_PATH:-$HOME/.espressif/idf6-tools}
[ -f "$IDF_PATH/export.sh" ] || { echo "No ESP-IDF in $IDF_PATH. Set IDF_PATH and IDF_TOOLS_PATH."; exit 1; }
FW=$(cd "$(dirname "$0")/.." && pwd)
. "$IDF_PATH/export.sh" >/dev/null 2>&1 || { echo "ESP-IDF tools are not complete: run $IDF_PATH/install.sh esp32c3"; exit 1; }
if [ "$1" = "--python" ]; then shift; exec python "$@"; fi
cd "$FW"
exec python "$IDF_PATH/tools/idf.py" "$@"
