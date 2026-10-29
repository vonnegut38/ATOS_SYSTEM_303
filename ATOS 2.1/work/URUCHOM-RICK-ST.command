#!/bin/bash
# Rick Dangerous (dyskietka .ST, kopia z wylaczonym AUTO\CHANGEHZ.PRG -> 50 Hz)
# na zwyklym Mega ST: 68000/8 MHz, 1 MB, EmuTOS 192 KB pod $FC0000 (gra liczy
# sume ROM-u spod $FD0000), monitor kolorowy.
# Sterowanie: SPACJA przechodzi przez oba intra; joystick = strzalki,
# OGIEN = lewy Option (Alt).  F1-F10 w intrze zmienia muzyke.
cd "$(dirname "$0")"; P=$(cd .. && pwd)
exec > "$P/work/rick/launch.log" 2>&1
exec "$P/../atari-030-port/hatari-joy" -c "$P/work/rick/rick.cfg" \
    --machine megast --cpulevel 0 --cpuclock 8 --memsize 1 --ttram 0 \
    --tos "$P/../atari-030-port/disk/emutos-pl-192k.img" --monitor rgb \
    --disk-a "$P/work/rick/RICK50.ST" --fastfdc off --acsi 0=none \
    --sound 44100 --confirm-quit false --window
