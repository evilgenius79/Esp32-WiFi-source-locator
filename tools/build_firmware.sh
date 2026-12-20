#!/bin/sh
# Builds ready-to-flash firmware files into firmware/ (not kept in git):
#
#   node0-xiao-c3-one-edge.bin ... node5-...   one file per sensor node id
#   node-update-xiao-c3.bin                     the node program alone, for the Tab5's SD card
#   tab5.bin                                    the M5Stack Tab5
#   tab5-update.bin                             the Tab5 again, as an update (see below)
#
# The node0... files and tab5.bin are complete images. Flash them at address
# 0x0, for example with
#   esptool --chip esp32c3 write-flash 0x0 firmware/node0-xiao-c3-one-edge.bin
# or with a browser-based flasher.
#
# node-update-xiao-c3.bin is not flashed from a computer: copy it onto the
# Tab5's microSD card and the Tab5 sends it to every node of that board type
# (nodes that run firmware version 4 or later; see "Updating the nodes from the
# SD card" in the README). One file does for all of them: a node keeps its own
# id and wiring through such an update.
#
# A complete image also erases the Tab5's saved settings (antenna directions,
# calibration, GPS pin). tab5-update.bin is the program alone: flashed at
# address 0x10000 onto a Tab5 that already runs this firmware, it leaves them
# as they are.
#
#   tools/build_firmware.sh                              six XIAO C3 nodes, one-edge wiring (D10/D8)
#   BOARD=s3 WIRING=standard NODES=4 tools/build_firmware.sh
#   FLIP=1 NODES=0 tools/build_firmware.sh               only the Tab5, screen turned 180 degrees
#
# BOARD is c3, s3 or c6. WIRING is one-edge (D10/D8) or standard (D4/D5).
# FLIP=1 makes the Tab5 start with its screen upside down, for one mounted the
# other way up ("Flip screen" on the Nodes tab changes it afterwards either way).
set -e
cd "$(dirname "$0")/.."
BOARD=${BOARD:-c3}
WIRING=${WIRING:-one-edge}
NODES=${NODES:-6}
FLIP=${FLIP:-0}
PIO_HOME=${PLATFORMIO_CORE_DIR:-$HOME/.platformio}
ESPTOOL="python3 $PIO_HOME/packages/tool-esptoolpy/esptool.py"
BOOT_APP0="$PIO_HOME/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin"

case "$WIRING" in
  one-edge) EXTRA="-DSAME_SIDE_WIRING" ;;
  standard) EXTRA="" ;;
  *) echo "WIRING must be one-edge or standard"; exit 1 ;;
esac
[ "$BOARD" = "c6" ] && EXTRA="$EXTRA -DUSE_EXT_ANTENNA"   # the C6 has to be told to use its U.FL connector

mkdir -p firmware
merge() {   # chip, bootloader offset, build dir, output
  $ESPTOOL --chip "$1" merge-bin -o "$4" \
    "$2" "$3/bootloader.bin" 0x8000 "$3/partitions.bin" 0xe000 "$BOOT_APP0" 0x10000 "$3/firmware.bin" >/dev/null
  echo "$4"
}

id=0
while [ "$id" -lt "$NODES" ]; do
  (cd node && PLATFORMIO_BUILD_FLAGS="-DNODE_ID=$id $EXTRA" pio run -e "$BOARD" >/dev/null 2>&1) || { echo "node build failed (id $id)"; exit 1; }
  merge "esp32$BOARD" 0x0 "node/.pio/build/$BOARD" "firmware/node$id-xiao-$BOARD-$WIRING.bin"
  id=$((id + 1))
done
if [ "$NODES" -gt 0 ]; then
  cp "node/.pio/build/$BOARD/firmware.bin" "firmware/node-update-xiao-$BOARD.bin"
  echo "firmware/node-update-xiao-$BOARD.bin   (for the Tab5's SD card, not for USB)"
fi

TAB5=tab5
[ "$FLIP" = "1" ] && TAB5=tab5-flipped
(cd tab5 && PLATFORMIO_BUILD_FLAGS="-DSCREEN_FLIP=$FLIP" pio run >/dev/null 2>&1) || { echo "Tab5 build failed"; exit 1; }
merge esp32p4 0x2000 tab5/.pio/build/tab5 "firmware/$TAB5.bin"
cp tab5/.pio/build/tab5/firmware.bin "firmware/$TAB5-update.bin"
echo "firmware/$TAB5-update.bin   (address 0x10000, keeps the saved settings)"
