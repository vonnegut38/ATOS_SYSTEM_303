#!/bin/bash
# Gry na obrazie: kazdy katalog work/games/<NAZWA> trafia do \GAMES\<NAZWA>.
# TOS.CFG z FULLSCREEN=1 = gra startuje w wylacznym trybie ST (system/st_excl.c).
# YOOMP: freeware (Dekadence), rozpowszechniany bez zmian
# razem z YOOMP.TXT.
# uzycie: mk-games.sh <obraz.img>
set -eu
P=$(cd "$(dirname "$0")/.." && pwd); IMG="$1"
for d in "$P"/work/games/*/; do
  n=$(basename "$d")
  for f in "$d"*; do
    python3 "$P/tools/install_boot_sys.py" "$IMG" "$f" --directory "GAMES/$n" --data > /dev/null
  done
done
echo "gry: $IMG"
