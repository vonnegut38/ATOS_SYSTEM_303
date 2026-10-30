#!/bin/bash
# ATOS z motywem AURORA (osobny obraz work/atos-aurora.img, budowany przez work/mk-aurora.sh).
# Mega ST + TF536 (68030/32 MHz, 64 MB TT-RAM) + ET4000/VOFA.
# Programy TOS: folder "TOS" na pulpicie.  Obraz: work/atos-aurora.img
# (budowany przez work/mk-merged.sh; zapisuje ustawienia podczas pracy).
# Gry pelnoekranowe ST (np. YOOMP) uruchamia URUCHOM-YOOMP-ST.command: w Hatari
# tryb ST wymaga monitora kolorowego, a pulpit ATOS dziala tylko z --mono.
cd "$(dirname "$0")"; P=$(cd .. && pwd)
exec > "$P/work/launch.log" 2>&1; echo "start $(date)"; exec "$P/../display-demo/hatari-scalony-20261017" \
    --machine megast --cpulevel 3 --cpuclock 32 --memsize 4 --ttram 64 \
    --tf536 on --graphics-card vofa --gfx-chip et4000 --mono \
    --tos "$P/build/bios_mste.bin" --patch-tos false --mmu off \
    --acsi 0=none --acsi 1=none --acsi 2=none --acsi 3=none \
    --acsi 4=none --acsi 5=none --acsi 6=none --acsi 7=none \
    --sound 44100 --natfeats on --confirm-quit false --statusbar false --borders false \
    --ide-master "$P/work/atos-aurora.img" --window
