#!/bin/zsh
# Buduje Hatari Aramis (aramis_v5) z emulacja NetUSBee (pendrive + RTL8019/slirp).
# Kopia poprzedniego pliku: build/src/hatari.przed-ethernet; przy bledzie wraca na miejsce.
HERE="${0:A:h}"
OUT="$HERE/work/hatari-build.out"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
cd -- "$HERE/../aramis_v5/hatari/hatari-src-aramis/build" || exit 1
echo "== START $(date)" > "$OUT"
[ -f src/hatari.przed-ethernet ] || cp src/hatari src/hatari.przed-ethernet
cmake --build . >> "$OUT" 2>&1
RC=$?
if [ $RC -eq 0 ]; then echo "== BUILD OK" >> "$OUT"; else
  echo "== BUILD FAILED ($RC)" >> "$OUT"; cp src/hatari.przed-ethernet src/hatari; fi
otool -L src/hatari | grep -i slirp >> "$OUT"
tail -3 "$OUT"
