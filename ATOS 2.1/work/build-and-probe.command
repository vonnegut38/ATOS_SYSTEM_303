#!/bin/bash
# Build the TOS world from port/emutos (in a temp copy), install it into a copy
# of work/world-probe.img and run work/probe_mmuconf.py on it.
#
#   ./build-and-probe.command            # both variants: thread + window
#   ./build-and-probe.command thread     # bring-up build (full Atari hardware)
#   ./build-and-probe.command window     # MACHINE_ATOS_WINDOW (no Atari chips)
#
# Everything lands in work/: bp-<variant>.build.log, bp-<variant>.result.txt,
# bp-<variant>.trace and the summary build-and-probe.result.txt.
set -u
cd "$(dirname "$0")"; WORK=$(pwd); P=$(cd .. && pwd)
export PATH="/opt/homebrew/bin:/usr/local/bin:$HOME/cross-mint/bin:$PATH"
for d in "$HOME"/cross-mint/*/bin "$HOME"/cross-mint/*/*/bin; do [ -d "$d" ] && PATH="$d:$PATH"; done
MAKE=$(command -v gmake || command -v make)
SUM="$WORK/build-and-probe.result.txt"
exec > >(tee "$SUM") 2>&1
echo "== build-and-probe $(date '+%F %T') =="
echo "make: $MAKE"; echo "gcc:  $(command -v m68k-elf-gcc || echo BRAK)"; m68k-elf-gcc --version 2>/dev/null | head -1
BASE="$WORK/world-probe.img"
[ -f "$BASE" ] || { echo "BRAK obrazu bazowego $BASE"; exit 1; }
VARIANTS=${1:-"window"}

echo; echo "######## kernel: make TOS=1 build/system/KERNEL.SYS"
( cd "$P" && "$MAKE" TOS=1 build/system/KERNEL.SYS ) > "$WORK/bp-kernel.build.log" 2>&1
krc=$?
echo "kernel build rc=$krc  (log: work/bp-kernel.build.log)"
if [ $krc -ne 0 ]; then
  grep -n -E ": error:|undefined reference|\*\*\*" "$WORK/bp-kernel.build.log" | head -30
  echo "przerywam: jadro sie nie buduje"; exit 1
fi
KTICKS=$(m68k-elf-nm "$P/build/system/kernel.elf" | awk '$3=="kernel_timer_ticks"{print $1}')
echo "kernel_timer_ticks @ 0x$KTICKS"
TMPB="${TMPDIR:-/tmp}/atos-world-build"

for v in $VARIANTS; do
  case $v in
    thread) DEFS="-DMACHINE_ATOS -DMACHINE_ATOS_THREAD" ;;
    window) DEFS="-DMACHINE_ATOS -DMACHINE_ATOS_THREAD -DMACHINE_ATOS_WINDOW" ;;
    *) echo "nieznany wariant $v"; continue ;;
  esac
  echo; echo "######## wariant: $v   DEF=$DEFS"
  B="$TMPB/$v"; rm -rf "$B"; mkdir -p "$B"
  rsync -a "$P/port/emutos/" "$B/emutos/"
  ( cd "$B/emutos" && "$MAKE" -k emutos.img ELF=1 DEF="-DTARGET_PRG $DEFS" ) > "$WORK/bp-$v.build.log" 2>&1
  rc=$?
  echo "build rc=$rc  (log: work/bp-$v.build.log)"
  if [ $rc -ne 0 ] || [ ! -f "$B/emutos/emutos.img" ]; then
    echo "--- bledy kompilacji (pierwsze 60) ---"
    grep -n -E ": error:|undefined reference|multiple definition|\*\*\*" "$WORK/bp-$v.build.log" | grep -v atos_pmstate | head -60
    continue
  fi
  python3 - "$B/emutos/emutos.img" <<'PY' || { echo "obraz swiata niepoprawny, pomijam probe"; continue; }
import struct,sys
d=open(sys.argv[1],'rb').read()
bra,ver,entry,beg,end=struct.unpack('>HHIII',d[:16])
print("emutos.img: %d B  bra=%04x entry=%08x os_beg=%08x os_end=%08x" % (len(d),bra,entry,beg,end))
sys.exit(0 if bra==0x602e and 0x03000000<=beg<0x03F00000 and beg<=entry<beg+len(d) else 1)
PY
  IMG="$WORK/bp-$v.img"
  cp -c "$BASE" "$IMG" 2>/dev/null || cp "$BASE" "$IMG"
  cp "$B/emutos/emutos.img" "$B/WORLD.IMG"
  python3 "$P/tools/install_boot_sys.py" "$IMG" "$B/WORLD.IMG" --data || { echo "instalacja WORLD.IMG nieudana"; continue; }
  python3 "$P/tools/install_boot_sys.py" "$IMG" "$P/build/system/KERNEL.SYS" || { echo "instalacja KERNEL.SYS nieudana"; continue; }
  cp "$B/emutos/emutos.map" "$WORK/bp-$v.map" 2>/dev/null
  KTICKS="$KTICKS" PROBE_TAG="bp-$v" python3 "$WORK/probe_mmuconf.py" "$IMG" > /dev/null 2>&1
  echo "--- probe ($v) ---"; grep "screen @" "$WORK/bp-$v.result.txt"
  sed -n '/== memory/,/== registers/p;/== trace/,/first 40/p;/== registers (log.out)/,$p' "$WORK/bp-$v.result.txt" | grep -v "first 40"
done
echo; echo "Gotowe. Podsumowanie: $SUM"
