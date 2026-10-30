#!/bin/bash
# Obraz z motywem AURORA: kopia atos-merged.img + biezace jadro/pulpit +
# ikony AURORA (ICONS.DAT), tapeta-obraz (WALL.DAT), LOOK.CFG (dock
# wysrodkowany i rozwiniety, cien etykiet), DOCK.CFG, DESKTOP.CFG (THEME=2,
# WALL=5, ikony po prawej).  atos-merged.img zostaje bez zmian.
# Dane motywu: tools/aurora_icons.py + tools/aurora_build.py -> work/theme/.
set -eu
P=$(cd "$(dirname "$0")/.." && pwd); W="$P/work"
OUT="$W/atos-aurora.img"; T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
cp "$W/atos-merged.img" "$OUT"
put() { python3 "$P/tools/install_boot_sys.py" "$OUT" "$@" > /dev/null; }
put "$P/build/system/KERNEL.SYS"
# swiat TOS z ostatniego testu "full" (jadro i swiat musza byc z tej samej wersji)
python3 "$P/tools/img_get.py" "$W/bp-full.img" '\SYSTEM\WORLD.IMG' "$T/WORLD.IMG" > /dev/null; put "$T/WORLD.IMG" --data
put "$P/build/system/DESKTOP.APP" --directory SYSTEM/APP
put "$P/build/system/FILEOPS.APP" --directory SYSTEM/APP
put "$P/build/system/SETTINGS.APP" --directory SYSTEM/APP
put "$W/theme/MENU.CFG" --data          # pasek menu: DESK FILE VIEW OPTIONS
put "$W/theme/ICONS.DAT" --data
put "$W/theme/WALL.DAT" --data
put "$P/build/system/STTOS.IMG" --data      # RAM-TOS trybu wylacznego ST (system/st_excl.c)
bash "$W/mk-sound.sh" "$OUT" > /dev/null   # MODPLAY + ESP32, utwory, PRE2
bash "$W/mk-games.sh" "$OUT" > /dev/null   # gry (TOS.CFG FULLSCREEN=1 -> tryb ST)
printf 'DOCK=CENTER\nDOCKOPEN=1\nSHADOW=1\nWALL=1\nWALLSEL=5\n' > "$T/LOOK.CFG"; put "$T/LOOK.CFG" --data
cat > "$T/DOCK.CFG" <<'D'
COMMANDER=\SYSTEM\APP\AC.APP
COMMAND=\SYSTEM\APP\COMMAND.APP
NOTE=\SYSTEM\APP\NOTE.APP
SYSINFO=\SYSTEM\APP\SYSINFO.APP
TASKMGR=\SYSTEM\APP\TASKMGR.APP
SETTINGS=\SYSTEM\APP\SETTINGS.APP
MODPLAY=\SYSTEM\APP\MODPLAY.APP
PLASMA=\SYSTEM\APP\PLASMA.APP
D
put "$T/DOCK.CFG" --data
# ikony programow (ID z system/icons_ids.h: 2 = arkanoid, 46 = muzyka, 58 = platformowe)
printf 'ICONS2\napp:\\SYSTEM\\APP\\PRE2.APP=58\napp:\\SYSTEM\\APP\\MODPLAY.APP=46\napp:\\SYSTEM\\APP\\ARKANOID.APP=2\n' > "$T/ICONS.CFG"; put "$T/ICONS.CFG" --data
# pulpit: motyw 2, tapeta 5, ikony w dwoch prawych kolumnach (800x600: kolumny 0..6)
cat > "$T/DESKTOP.CFG" <<'D'
RES=3
THEME=2
WALL=5
TOSTA=0
TOSTT=0
My Atari=6,0
TOS=6,1
TERMINAL=6,2
SYSINFO=6,3
COMMANDER=6,4
SYSTOS=6,5
TRASH=6,6
MODPLAY=5,0
PRE2=5,1
TASKMGR=5,2
PLASMA=5,3
ARKANOID=5,4
FLASHBACK=5,5
D
put "$T/DESKTOP.CFG" --data
echo "gotowe: $OUT"
