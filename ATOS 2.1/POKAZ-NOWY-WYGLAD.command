#!/bin/zsh
# Buduje jadro z nowym wygladem (czcionka UI, plaskie ramki, menu) i pokazuje
# je w Hatari na KOPII obrazu ATOS_AKTUALNY (oryginal zostaje nietkniety).
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
LOG=work/nowy-wyglad.log
pkill -f "atos-nowy-wyglad.img" 2>/dev/null; sleep 1
mkdir -p work
echo "BUILD $(date)" > $LOG
if ! gmake TOS=1 -j8 >> $LOG 2>&1; then
  echo "BUILD FAILED" >> $LOG; tail -30 $LOG; echo; echo "Blad kompilacji - nacisnij Enter"; read; exit 1
fi
echo "BUILD OK" >> $LOG
IMG=/tmp/atos-nowy-wyglad.img
rm -f $IMG
cp -c ../ATOS_AKTUALNY/ATOS.img $IMG
python3 tools/install_boot_sys.py $IMG build/system/KERNEL.SYS >> $LOG 2>&1
python3 tools/install_boot_sys.py $IMG build/system/DESKTOP.APP --directory SYSTEM/APP >> $LOG 2>&1
python3 tools/install_boot_sys.py $IMG build/system/FILEOPS.APP --directory SYSTEM/APP >> $LOG 2>&1
rm -rf /tmp/atos-nowy-menu; mkdir -p /tmp/atos-nowy-menu
cp config/system/MENU.CFG /tmp/atos-nowy-menu/
python3 tools/install_tree.py $IMG '\SYSTEM' /tmp/atos-nowy-menu >> $LOG 2>&1
echo "IMAGE OK, HATARI START $(date)" >> $LOG
# Most do Claude: polecenia Hatari (hatari-debug screenshot, hatari-event ...)
# dopisane do work/hatari-cmd.txt trafiaja do FIFO emulatora; zrzuty w work/shots.
FIFO=/tmp/atos-nowy.fifo; rm -f $FIFO
mkdir -p work/shots; : > work/hatari-cmd.txt
( while [ ! -p $FIFO ]; do sleep 0.2; done
  exec 3>$FIFO
  while true; do
    if [ -s work/hatari-cmd.txt ]; then
      mv work/hatari-cmd.txt work/hatari-cmd.run; : > work/hatari-cmd.txt
      while IFS= read -r line; do
        case "$line" in sleep*) sleep ${line#sleep } ;; *) print -r -- "$line" >&3 ;; esac
      done < work/hatari-cmd.run
      echo "DONE $(date +%s)" > work/hatari-cmd.done
    fi
    sleep 0.3
  done ) &
BRIDGE=$!
../ATOS_AKTUALNY/hatari --cmd-fifo $FIFO -c ../ATOS_AKTUALNY/hatari.cfg --memsize 4 --machine megast --cpulevel 3 --cpuclock 32 --tf536 on --ttram 64 --graphics-card vofa --gfx-chip et4000 --monitor rgb --mmu on --cpu-exact off --compatible off --fast-forward off --patch-tos false --statusbar false --borders false --zoom 1 --sound off --natfeats on --confirm-quit false --window --tos ../ATOS_AKTUALNY/BIOS.bin --ide-master $IMG --acsi 0=none --log-file work/nowy-wyglad-hatari.log > work/nowy-wyglad-console.log 2>&1
kill $BRIDGE 2>/dev/null
echo "HATARI END $(date)" >> $LOG
