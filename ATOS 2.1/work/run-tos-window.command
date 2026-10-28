#!/bin/bash
# ATOS + TOS world in a window: Mega ST + TF536 (68030, 64 MB TT) + ET4000.
# Uses a copy of the last "full" test image (work/bp-full.img), so the next
# automatic test run cannot overwrite the disk while you use it.
cd "$(dirname "$0")"; P=$(cd .. && pwd)
IMG="$P/work/tos-window.img"
cp -c "$P/work/bp-full.img" "$IMG" 2>/dev/null || cp "$P/work/bp-full.img" "$IMG"
exec "$P/../atari-030-port/hatari-tf536" \
    --machine megast --cpulevel 3 --cpuclock 32 --memsize 4 --ttram 64 \
    --tf536 on --graphics-card vofa --gfx-chip et4000 --mono \
    --tos "$P/build/bios_mste.bin" --patch-tos false \
    --acsi 0=none --acsi 1=none --acsi 2=none --acsi 3=none \
    --acsi 4=none --acsi 5=none --acsi 6=none --acsi 7=none \
    --sound off --confirm-quit false \
    --ide-master "$IMG" --window
