#!/bin/bash
# YOOMP (freeware, Dekadence) w trybie wylacznym ST: ATOS startuje i od razu
# oddaje maszyne RAM-TOS-owi, ktory uruchamia C:\GAMES\YOOMP\YOOMP.PRG; obraz
# ST pokazuje karta ET4000 (system/st_excl.c).  Obraz: work/atos-gry.img
# (atos-aurora.img + \SYSTEM\STMODE.GO, budowany przez work/mk_gry.py).
# Joystick w porcie 1: strzalki, OGIEN = lewy Option (Alt).  Ogien startuje gre.
# Hatari: monitor kolorowy (gra ustawia niska rozdzielczosc) i --mmu on.
cd "$(dirname "$0")"; P=$(cd .. && pwd)
exec > "$P/work/launch-gry.log" 2>&1; echo "start $(date)"
exec "$P/../display-demo/hatari-scalony-20261017" -c "$P/work/atos-joy.cfg" \
    --machine megast --cpulevel 3 --cpuclock 32 --memsize 4 --ttram 64 \
    --tf536 on --graphics-card vofa --gfx-chip et4000 --monitor rgb \
    --tos "$P/build/bios_mste.bin" --patch-tos false --mmu on \
    --acsi 0=none --acsi 1=none --acsi 2=none --acsi 3=none \
    --acsi 4=none --acsi 5=none --acsi 6=none --acsi 7=none \
    --sound 44100 --natfeats on --confirm-quit false --statusbar false --borders false \
    --ide-master "$P/work/atos-gry.img" --window
