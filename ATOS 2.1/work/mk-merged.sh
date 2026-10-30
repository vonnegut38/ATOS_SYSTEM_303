#!/bin/bash
# Scalony obraz: ATOS_AKTUALNY/ATOS.img (zestaw uzytkownika: gry, MODPLAY,
# PRE2, ustawienia) + biezacy build ze zrodel ATOS 2.1 + swiat TOS w oknie
# (WORLD.IMG/TOSDISK.IMG z ostatniego testu full) + programy TOS w \TOS,
# widoczne na pulpicie jako folder "TOS".  Oryginal nie jest zmieniany.
set -eu
P=$(cd "$(dirname "$0")/.." && pwd); W="$P/work"
SRC="$P/../ATOS_AKTUALNY/ATOS.img"; OUT="$W/atos-merged.img"; FULL="$W/bp-full.img"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
cp "$SRC" "$OUT"
put() { python3 "$P/tools/install_boot_sys.py" "$OUT" "$@" > /dev/null; }
# 1. biezacy build (ten sam zestaw co wariant "full" testow)
for n in BOOT.SYS KERNEL.SYS ACSI.SYS CORE.SYS VFS.SYS PROC.SYS TIMER.SYS EVENT.SYS INPUT.SYS SHELL.SYS TOS.SYS VOFA.SYS INIT.APP GFX.APP GUI.APP; do
  [ -f "$P/build/system/$n" ] && put "$P/build/system/$n"
done
for n in DESKTOP.APP SYSINFO.APP SETTINGS.APP TASKMGR.APP AC.APP FILEOPS.APP; do
  [ -f "$P/build/system/$n" ] && put "$P/build/system/$n" --directory SYSTEM/APP
done
# nowy pulpit rysuje ikony z ICONS.DAT (bez niego pulpit jest pusty)
put "$P/build/system/ICONS.DAT" --data
cp "$P/build/system/VOFA.SYS" "$T/ET4000.SYS"; put "$T/ET4000.SYS" --directory SYSTEM/DRV
put "$W/theme/MENU.CFG" --data          # pasek menu DESK FILE VIEW OPTIONS
# 2. swiat TOS (z obrazu ostatniego udanego testu)
for n in WORLD.IMG WORLD.GO TOSDISK.IMG; do
  python3 "$P/tools/img_get.py" "$FULL" "\\SYSTEM\\$n" "$T/$n" > /dev/null; put "$T/$n" --data
done
# 3. programy TOS: \TOS\<NAZWA>, kazdy we wlasnym katalogu (= dysk H: programu)
A="$P/../AtariSoft/unpacked"; S="$T/tos"; mkdir -p "$S"
cp -R "$A/KOBOLD35" "$S/KOBOLD"; cp -R "$A/PAPILLON.304_SP1_German" "$S/PAPILLON"
cp -R "$A/PIXART_E.452" "$S/PIXART"; cp -R "$A/Papyrus X/Papyrus X" "$S/PAPYRUS"
cp -R "$A/STARDUST/STARDUST" "$S/STARDUST"
mkdir -p "$S/SYSINFO" "$S/HWTEST"; cp "$P/../SYSINF833.PRG" "$S/SYSINFO/SYSINFO.PRG"
cp "$P/build/system/HWTEST.TOS" "$S/HWTEST/"; printf 'WRITE=1\r\n' > "$S/HWTEST/TOS.CFG"
# .APP to na pulpicie ATOS program natywny: programy GEM dostaja .PRG
mv "$S/PIXART/pixart.app" "$S/PIXART/PIXART.PRG"; mv "$S/PAPYRUS/papyrus.app" "$S/PAPYRUS/PAPYRUS.PRG"
for d in "$S"/*; do
  python3 "$P/tools/install_tree.py" "$OUT" "\\TOS\\$(basename "$d")" "$d" > "$T/tree.log" 2>&1 || { echo "tree $(basename "$d") FAILED"; tail -3 "$T/tree.log"; }
done
# 4. folder TOS na pulpicie
python3 "$P/tools/img_get.py" "$OUT" '\SYSTEM\LAUNCH.CFG' "$T/LAUNCH.CFG" > /dev/null
grep -q '^TOS=' "$T/LAUNCH.CFG" || printf 'TOS=*D\\TOS\n' >> "$T/LAUNCH.CFG"; put "$T/LAUNCH.CFG" --data
python3 "$P/tools/img_get.py" "$OUT" '\SYSTEM\DESKTOP.CFG' "$T/DESKTOP.CFG" > /dev/null
grep -q '^TOS=' "$T/DESKTOP.CFG" || printf 'TOS=2,1\n' >> "$T/DESKTOP.CFG"; put "$T/DESKTOP.CFG" --data
# 5. tryb wylaczny ST: RAM-TOS + gry z TOS.CFG FULLSCREEN=1 (\GAMES\YOOMP)
put "$P/build/system/STTOS.IMG" --data
bash "$W/mk-games.sh" "$OUT" > /dev/null
echo "gotowe: $OUT"
python3 "$P/tools/img_dir.py" "$OUT" '\TOS' | tr '\n' ' '; echo
