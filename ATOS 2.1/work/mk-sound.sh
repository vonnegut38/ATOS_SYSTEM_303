#!/bin/bash
# Dzwiek na obrazie: MODPLAY.APP (Yamaha + ESP32 Sound Accelerator, MOD/XM/S3M
# przez libxmp emulowanego ESP32), jego utwory, nowszy PRE2.APP i oryginalne
# .MOD gry PRE2 (wysylane do akceleratora zamiast renderowanych .MUS).
# Zrodlo plikow: display-demo/demo-guard.img (wersje dzialajace 15-17.10).
# Wymaga Hatari z NF_ATOS_SOUND i --natfeats on (launchery URUCHOM-*).
# uzycie: mk-sound.sh <obraz.img>
set -eu
P=$(cd "$(dirname "$0")/.." && pwd); S="$P/work/sound"; IMG="$1"
put() { python3 "$P/tools/install_boot_sys.py" "$IMG" "$@" > /dev/null; }
for f in MODPLAY.APP PRE2.APP SIREN.XM REFLECTR.XM ADVENT.S3M DEMON.S3M AWAKE.S3M OXYGEN.XM ALGAR4K.XM; do
  put "$S/$f" --directory SYSTEM/APP
done
for f in "$S"/PRE2/*.MOD; do put "$f" --directory GAMES/PRE2; done
echo "dzwiek: $IMG"
