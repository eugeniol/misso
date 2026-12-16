#!/bin/sh
# Upload misso/data (surface.json, conf.json, presets.json) to the board's flash filesystem.
# Sounds you saved with Record (saved.json on the board) are read back first and kept.
#
#   ./upload_fs.sh                  # first /dev/cu.usbmodem* port
#   ./upload_fs.sh /dev/cu.usbmodem21101
#   ./upload_fs.sh --fresh          # don't keep saved.json: back to the built-in sounds
#
# Close knobs.py / midi_bridge.py first: they hold the serial port.
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
TOOLS="$HOME/Library/Arduino15/packages/esp32/tools"
MKLFS=$(ls "$TOOLS"/mklittlefs/*/mklittlefs | tail -1)
ESPTOOL=$(ls "$TOOLS"/esptool_py/*/esptool | tail -1)

FRESH=0
PORT=""
for a in "$@"; do
  case "$a" in
    --fresh) FRESH=1 ;;
    *) PORT="$a" ;;
  esac
done
[ -n "$PORT" ] || PORT=$(ls /dev/cu.usbmodem* 2>/dev/null | head -1)
[ -n "$PORT" ] || { echo "no board found on /dev/cu.usbmodem*"; exit 1; }

# filesystem partition from the last build, else the default 4 MB layout
OFFSET=0x290000
SIZE=0x160000
if [ -f "$HERE/build/partitions.csv" ]; then
  LINE=$(grep -E '^[[:space:]]*spiffs' "$HERE/build/partitions.csv" | tr -d ' ')
  OFFSET=$(echo "$LINE" | cut -d, -f4)
  SIZE=$(echo "$LINE" | cut -d, -f5)
fi

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
mkdir "$TMP/stage" "$TMP/old"
cp "$HERE"/data/*.json "$TMP/stage/"

if [ "$FRESH" = 0 ]; then
  echo "reading the board's filesystem to keep your saved sounds..."
  "$ESPTOOL" --chip esp32c3 --port "$PORT" read-flash "$OFFSET" "$SIZE" "$TMP/old.bin" >/dev/null
  if "$MKLFS" -u "$TMP/old" -b 4096 -p 256 -s "$SIZE" "$TMP/old.bin" >/dev/null 2>&1 && [ -f "$TMP/old/saved.json" ]; then
    cp "$TMP/old/saved.json" "$TMP/stage/"
    cp "$TMP/old/saved.json" "$HERE/saved.backup.json"
    echo "kept saved.json (a copy is in misso/saved.backup.json)"
  else
    echo "no saved.json on the board yet"
  fi
fi

"$MKLFS" -c "$TMP/stage" -b 4096 -p 256 -s "$SIZE" "$TMP/fs.bin" >/dev/null
echo "writing $(ls "$TMP/stage" | tr '\n' ' ')to $PORT at $OFFSET"
"$ESPTOOL" --chip esp32c3 --port "$PORT" write-flash "$OFFSET" "$TMP/fs.bin" >/dev/null
echo "done; the board restarts and reads the new files"
