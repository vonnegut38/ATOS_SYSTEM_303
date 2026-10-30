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
exec 2>"$WORK/.bp-stderr"; echo "start $(date) args=$*" >&2
# work/.launch: start the interactive ATOS + TOS window for the user instead
# of a test run (Hatari detached, the watcher keeps listening).
# work/.nmsize: symbol sizes of one object (desktop 32 KB budget)
if [ -f "$WORK/.nmsize" ]; then
  o=$(tr -cd 'A-Za-z0-9_./-' < "$WORK/.nmsize"); rm -f "$WORK/.nmsize"
  ( cd "$P" && m68k-elf-nm -S --size-sort "$o" > "$WORK/nmsize.txt" 2>&1; m68k-elf-size -A "$o" >> "$WORK/nmsize.txt" 2>&1 )
  case "$o" in *.elf) ( cd "$P" && m68k-elf-objdump -d -h "$o" > "$WORK/objdump.txt" 2>&1 ) ;; esac
  exit 0
fi
# work/.pyscript: run one python script from work/ (ad-hoc emulator tests).
if [ -f "$WORK/.pyscript" ]; then
  S=$(tr -cd 'A-Za-z0-9_.-' < "$WORK/.pyscript"); rm -f "$WORK/.pyscript"
  python3 "$WORK/$S" > "$WORK/pyscript.log" 2>&1; echo "rc=$?" >> "$WORK/pyscript.log"; exit 0
fi
# work/.mkaurora: rebuild atos-aurora.img here on the Mac (the VM's copy of
# an 800 MB image through the folder mount is too slow), then go on.
if [ -f "$WORK/.mkaurora" ]; then
  rm -f "$WORK/.mkaurora"; bash "$WORK/mk-aurora.sh" > "$WORK/mkaurora.log" 2>&1; echo "rc=$?" >> "$WORK/mkaurora.log"
  [ -f "$WORK/.probeimg" ] || exit 0
fi
# work/.probeimg: only screenshot the given images (one path per line).
if [ -f "$WORK/.probeimg" ]; then
  while read -r im; do
    [ -z "$im" ] && continue; t=$(basename "$im" .img)
    cp "$im" "$WORK/pi-$t.img"
    KS=$(m68k-elf-nm "$P/build/system/kernel.elf" | awk '$3 ~ /^kdbg_uf_/ || $3=="kdbg_floppy_status" || $3=="kdbg_floppy_op" || $3=="kdbg_floppy_back" || $3=="wm_damage_pixels" || $3=="kdbg_flush_words" || $3=="kdbg_flush_area" || $3=="wm_frames" || $3=="kdbg_recompose_cycles" || $3=="kdbg_deco_cycles" || $3=="kdbg_flush_cycles" || $3=="ksess_mx" || $3=="ksess_my" || $3 ~ /^kdbg_(batch|dir|kind|rt|vflush)_(cyc|n|max)$/ || $3 ~ /^kdbg_excl_/ || $3=="kdbg_vbench" || $3=="kdbg_vring" || $3=="kdbg_vring_i" {printf "%s=%s ", $3, $1}')"$(cat "$WORK/.ksx" 2>/dev/null)"
    PROBE_TRACE="$(cat "$WORK/.trace" 2>/dev/null || echo mem,io_write)" KSYMS="$KS" PROBE_TAG="pi-$t" python3 "$WORK/probe_mmuconf.py" "$WORK/pi-$t.img" > /dev/null 2>&1
    [ -f "$WORK/.keepimg" ] || rm -f "$WORK/pi-$t.img"
  done < "$WORK/.probeimg"
  rm -f "$WORK/.probeimg"; exit 0
fi
if [ -f "$WORK/.launch" ]; then
  L=$(tr -cd 'A-Za-z0-9_.-' < "$WORK/.launch"); rm -f "$WORK/.launch"
  case "$L" in URUCHOM-*.command) ;; *) L=URUCHOM-ATOS-TOS.command ;; esac
  # An older Hatari still holding the same image makes the new one start
  # WITHOUT the disk ("Locking IDE HD file for writing failed"): close it.
  IMG=$(grep -o 'work/atos-[a-z]*\.img' "$WORK/$L" | head -1)
  [ -n "$IMG" ] && pkill -f "hatari.*$IMG" && sleep 2
  case "$L" in *RICK*) pkill -f "hatari.*rick/RICK" && sleep 2 ;; esac
  open "$WORK/$L"
  exit 0
fi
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
# The background runner (watch-and-run) may be an older copy: .variant wins.
[ -f "$WORK/.variant" ] && VARIANTS=$(tr -cd 'a-z ' < "$WORK/.variant")

KTARGET=build/system/KERNEL.SYS
case "$VARIANTS" in *full*) KTARGET=all ;; esac
echo; echo "######## kernel: make TOS=1 $KTARGET"
( cd "$P" && "$MAKE" TOS=1 -j4 $KTARGET ) > "$WORK/bp-kernel.build.log" 2>&1
krc=$?
echo "kernel build rc=$krc  (log: work/bp-kernel.build.log)"
if [ $krc -ne 0 ]; then
  grep -n -E ": error:|undefined reference|\*\*\*" "$WORK/bp-kernel.build.log" | head -30
  echo "przerywam: jadro sie nie buduje"; exit 1
fi
( cd "$P" && "$MAKE" TOS=1 build/system/TOSBENCH.PRG build/system/ATOSRUN.PRG build/system/HWTEST.TOS ) >> "$WORK/bp-kernel.build.log" 2>&1 || echo "TOSBENCH.PRG build FAILED"
KTICKS=$(m68k-elf-nm "$P/build/system/kernel.elf" | awk '$3=="kernel_timer_ticks"{print $1}')
echo "kernel_timer_ticks @ 0x$KTICKS"
KSYMS=$(m68k-elf-nm "$P/build/system/kernel.elf" | awk '$3=="kdbg_loop_calls"||$3=="g_world_slices"||$3=="g_world_enabled"||$3=="world_trap_seen"||$3=="g_world_presents"||$3=="g_world_present_rows"||$3=="g_world_disk_extents"||$3=="g_world_disk_lasterr"||$3=="g_world_fs_calls"||$3=="g_world_fs_errors"||$3=="g_world_runs"||$3=="g_world_run_refused"||$3=="g_world_disk_reads"||$3=="g_world_disk_errors"||$3=="g_world_disk_log"||$3=="g_world_disk_peek"||$3=="world_page0"||$3=="g_world_keys"||$3=="g_world_mouse_packets"||$3=="g_world_fs_writes"||$3=="g_world_fs_commits"||$3=="g_world_fs_denied"||$3=="g_world_window_ended"||$3=="g_world_window_closed"||$3=="g_world_kills_done"||$3=="g_world_kills_asked"||$3=="g_world_kills_given_up"{printf "%s=%s ", $3, $1}')"$(cat "$WORK/.ksx" 2>/dev/null)"
echo "ksyms: $KSYMS"
TMPB="${TMPDIR:-/tmp}/atos-world-build"

for v in $VARIANTS; do
  case $v in
    thread) DEFS="-DMACHINE_ATOS -DMACHINE_ATOS_THREAD" ;;
    window|full) DEFS="-DMACHINE_ATOS -DMACHINE_ATOS_THREAD -DMACHINE_ATOS_WINDOW $(cat "$WORK/.extradef" 2>/dev/null)" ;;
    ref) continue ;;            # only the reference machines below
    kernel) continue ;;         # KERNEL.SYS only (no world, no probe)
    *) echo "nieznany wariant $v"; continue ;;
  esac
  echo; echo "######## wariant: $v   DEF=$DEFS"
  B="$TMPB/$v"; rm -rf "$B"; mkdir -p "$B"
  rsync -a "$P/port/emutos/" "$B/emutos/"
  # macOS sometimes kills a host tool (localise) right after it is linked
  # ("Trace/BPT trap: 5"); a second make reuses the binary and goes through.
  for attempt in 1 2 3; do
    ( cd "$B/emutos" && "$MAKE" -k emutos.img ELF=1 DEF="-DTARGET_PRG $DEFS" ) > "$WORK/bp-$v.build.log" 2>&1
    rc=$?
    [ $rc -eq 0 ] && break
    grep -q "Trace/BPT trap" "$WORK/bp-$v.build.log" || break
    echo "build: host tool crashed (attempt $attempt), retrying"; sleep 2
  done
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
  if [ "$v" = full ]; then
    # Full ATOS (desktop + apps) from work/atos-v2.img, current build, + world.
    cp -c "$WORK/atos-v2.img" "$IMG" 2>/dev/null || cp "$WORK/atos-v2.img" "$IMG"
    for n in BOOT.SYS KERNEL.SYS ACSI.SYS CORE.SYS VFS.SYS PROC.SYS TIMER.SYS EVENT.SYS INPUT.SYS SHELL.SYS TOS.SYS VOFA.SYS INIT.APP GFX.APP GUI.APP; do
      [ -f "$P/build/system/$n" ] && python3 "$P/tools/install_boot_sys.py" "$IMG" "$P/build/system/$n" > /dev/null
    done
    for n in DESKTOP.APP SYSINFO.APP SETTINGS.APP TASKMGR.APP AC.APP; do
      [ -f "$P/build/system/$n" ] && python3 "$P/tools/install_boot_sys.py" "$IMG" "$P/build/system/$n" --directory SYSTEM/APP > /dev/null
    done
    cp "$P/build/system/VOFA.SYS" "$B/ET4000.SYS" && python3 "$P/tools/install_boot_sys.py" "$IMG" "$B/ET4000.SYS" --directory SYSTEM/DRV > /dev/null
    printf 'go\n' > "$B/WORLD.GO"; python3 "$P/tools/install_boot_sys.py" "$IMG" "$B/WORLD.GO" --data > /dev/null
    if [ -f "$WORK/.ttpolicy" ]; then printf 'tt\n' > "$B/WORLD.TT"; python3 "$P/tools/install_boot_sys.py" "$IMG" "$B/WORLD.TT" --data > /dev/null; echo "policy: all programs in TT-RAM (WORLD.TT)"; fi
    # The world's own C: (a disk image in a file, see system/world.c).
    cp "$P/../SYSINF833.PRG" "$B/SYSINFO.PRG" 2>/dev/null
    DISKFILES=(); for f in "$B/SYSINFO.PRG" "$P/build/system/TOSPROBE.PRG" "$P/build/system/TOSDEMO.PRG" "$P/build/system/TOSCOL.PRG"; do [ -f "$f" ] && DISKFILES+=("$f"); done
    python3 "$P/tools/mk_tos_disk.py" "$B/TOSDISK.IMG" "${DISKFILES[@]}" "$P/build/system/ATOSRUN.PRG" --autorun "$(cat "$WORK/.autorun" 2>/dev/null || echo ATOSRUN.PRG)"
    python3 "$P/tools/install_boot_sys.py" "$IMG" "$B/TOSDISK.IMG" --data > /dev/null && echo "TOSDISK.IMG installed"
    # TOS programs on the ATOS volume, for double-click tests: \TOS\<name>
    for t in KOBOLD=AtariSoft/unpacked/KOBOLD35 PIXART=AtariSoft/unpacked/PIXART_E.452 PAPILLON=AtariSoft/unpacked/PAPILLON.304_SP1_German; do
      python3 "$P/tools/install_tree.py" "$IMG" "\\TOS\\${t%%=*}" "$P/../${t#*=}" > /dev/null 2>&1 || echo "tree ${t%%=*} FAILED"
    done
    python3 "$P/tools/install_boot_sys.py" "$IMG" "$B/SYSINFO.PRG" --directory TOS > /dev/null 2>&1
    echo "full image: atos-v2.img + current build + WORLD.GO"
  else
  cp -c "$BASE" "$IMG" 2>/dev/null || cp "$BASE" "$IMG"
  fi
  cp "$B/emutos/emutos.img" "$B/WORLD.IMG"
  python3 "$P/tools/install_boot_sys.py" "$IMG" "$B/WORLD.IMG" --data || { echo "instalacja WORLD.IMG nieudana"; continue; }
  python3 "$P/tools/install_boot_sys.py" "$IMG" "$P/build/system/KERNEL.SYS" || { echo "instalacja KERNEL.SYS nieudana"; continue; }
  cp "$B/emutos/emutos.map" "$WORK/bp-$v.map" 2>/dev/null
  KSYMS="$KSYMS" KTICKS="$KTICKS" PROBE_TAG="bp-$v" python3 "$WORK/probe_mmuconf.py" "$IMG" > /dev/null 2>&1
  echo "--- probe ($v) ---"; grep -E "screen @|ATOS screen" "$WORK/bp-$v.result.txt"
  sed -n '/== memory/,/== registers/p;/== trace/,/first 40/p;/== registers (log.out)/,$p' "$WORK/bp-$v.result.txt" | grep -v "first 40"
done
# ---- TOS program matrix: work/.programs = tag|DIR=host-dir (relative to
# Deepseek_test)|autorun path on C:.  Reuses bp-full.img (current build).
if [ -f "$WORK/.programs" ] && [ -f "$WORK/bp-full.img" ]; then
  echo; echo "######## TOS programs"
  B="$TMPB/progs"; mkdir -p "$B"
  mkdir -p "$WORK/hwtest" "$WORK/hwtest-ro" "$WORK/hwloop"
  if [ -f "$P/build/system/HWTEST.TOS" ]; then
    cp "$P/build/system/HWTEST.TOS" "$WORK/hwtest/"; cp "$P/build/system/HWTEST.TOS" "$WORK/hwtest-ro/"
    printf 'WRITE=1\r\n' > "$WORK/hwtest/TOS.CFG"
    cp "$P/build/system/HWTEST.TOS" "$WORK/hwloop/"; printf 'x' > "$WORK/hwloop/LOOP.FLG"
  fi
  while IFS='|' read -r tag tree auto atree runpath getpath; do
    [ -z "$tag" ] && continue
    IMG="$WORK/bp-prog.img"
    cp -c "$WORK/bp-full.img" "$IMG" 2>/dev/null || cp "$WORK/bp-full.img" "$IMG"
    d=${tree%%=*}; h=${tree#*=}
    TREEARG=(); [ "$tree" != "-" ] && TREEARG=(--tree "$d=$P/../$h")
    python3 "$P/tools/mk_tos_disk.py" "$B/TOSDISK.IMG" "$B/../full/SYSINFO.PRG" "$P/build/system/TOSBENCH.PRG" "$P/build/system/ATOSRUN.PRG" ${TREEARG[@]+"${TREEARG[@]}"} --autorun "$auto" > "$WORK/prog-$tag.disk.log" 2>&1 \
      || { echo "$tag: disk FAILED"; tail -3 "$WORK/prog-$tag.disk.log"; continue; }
    python3 "$P/tools/install_boot_sys.py" "$IMG" "$B/TOSDISK.IMG" --data > /dev/null
    if [ -n "${runpath:-}" ]; then   # simulated double-click on the ATOS desktop
      printf '%s\n' "$runpath" | sed 's/;/\
/' > "$B/WORLD.RUN"; python3 "$P/tools/install_boot_sys.py" "$IMG" "$B/WORLD.RUN" --data > /dev/null
    fi
    if [ -n "${atree:-}" ]; then   # program on the ATOS volume, under \TOS\DIR (drive H: of the world)
      ad=${atree%%=*}; ah=${atree#*=}
      python3 "$P/tools/install_tree.py" "$IMG" "\\TOS\\$ad" "$P/../$ah" > "$WORK/prog-$tag.atos.log" 2>&1 || echo "$tag: ATOS tree FAILED"
    fi
    KSYMS="$KSYMS" KTICKS="$KTICKS" PROBE_TAG="prog-$tag" python3 "$WORK/probe_mmuconf.py" "$IMG" > /dev/null 2>&1
    echo "--- $tag ($auto): $(grep -c . "$WORK/prog-$tag.disk.log") disk lines"
    grep -E "screen @|ATOS screen:|world_trap_seen|g_world_disk_errors" "$WORK/prog-$tag.result.txt" | tail -4
    if python3 "$P/tools/img_get.py" "$IMG" '\SYSTEM\TOSDISK.IMG' "$B/got.img" > /dev/null 2>&1 &&
       python3 "$P/tools/img_get.py" "$B/got.img" '\BENCH.TXT' "$WORK/prog-$tag.bench.txt" > /dev/null 2>&1; then
      echo "BENCH ($tag): $(tr -d '\r' < "$WORK/prog-$tag.bench.txt" | tr '\n' ' ')"
    fi
    if [ -n "${getpath:-}" ]; then   # files the program wrote on the ATOS volume
      for gp in $getpath; do
        if python3 "$P/tools/img_get.py" "$IMG" "$gp" "$B/got.bin" > /dev/null 2>&1; then
          echo "ATOS file $gp: $(wc -c < "$B/got.bin" | tr -d ' ') B"
        else echo "ATOS file $gp: absent"; fi
      done
    fi
  done < "$WORK/.programs"
fi
# ---- reference machines for TOSBENCH (work/.benchref present): EmuTOS 256k
# on a Mega STE at 8 MHz (= ST bus speed) and 16 MHz + cache, GEMDOS drive C:.
if [ -f "$WORK/.benchref" ] && [ -f "$P/build/system/TOSBENCH.PRG" ]; then
  echo; echo "######## TOSBENCH reference machines"
  ROM="$P/../work/emutos-build/etos256us.img"
  for cfg in "ste 8" "ste 16"; do
    set -- $cfg; m=$1; mhz=$2; R="$P/../atos2-tools/shots/ref-$m-$mhz"; rm -rf "$R"; mkdir -p "$R/C"
    cp "$P/build/system/TOSBENCH.PRG" "$R/C/"
    printf '#R 02\r\n#Z 01 C:\\TOSBENCH.PRG@\r\n#E 1A E0 00 00 60\r\n#M 00 00 00 FF C DISK C@ @\r\n#G 06 FF *.PRG@ @\r\n#T 00 07 03 FF   TRASH@ @\r\n' > "$R/C/EMUDESK.INF"
    RES=$(python3 "$WORK/bench_ref.py" "$m" "$mhz" "$R")
    echo "BENCH ref $m ${mhz}MHz: $RES"
  done
fi
echo; echo "Gotowe. Podsumowanie: $SUM"
