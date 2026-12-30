#!/bin/zsh
# DISKS.APP: build, obraz testowy, test w Hatari (pusty IDE slave). Wynik: work/DISKS-ALL.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
S=work/DISKS-ALL.TXT
echo "== $(date '+%F %T') start" > $S
gmake TOS=1 -j8 > work/disks-build.out 2>&1; echo "build rc $?" >> $S
grep -E " error|Error [0-9]|undefined" work/disks-build.out | head -20 >> $S
m68k-elf-nm build/system/disks_app.elf | grep -E "di3|clz" >> $S
[[ -f build/system/DISKS.APP ]] || { echo "== brak DISKS.APP" >> $S; exit 1; }
bash tools/mk_test_image.sh >> $S 2>&1
python3 tools/disks_test.py > work/disks-test.out 2>&1
cat work/disks-test.out >> $S
echo "== $(date '+%F %T') koniec" >> $S
if grep -q "WYNIK: PASS" work/disks-test.out; then
  ./ATOS-COMMIT.command > /dev/null 2>&1; tail -2 work/COMMIT.TXT >> $S
else echo "== test FAIL - bez commita i obrazu" >> $S; exit 1; fi
T=$(mktemp -d); mkdir -p $T/wz; cp docs/SMB_WZOR.CFG $T/wz/
python3 tools/mk_release_image.py --source ../ATOS_AKTUALNY/ATOS.img --build build --out $T/ATOS21_beta4_IDE_ACSI.img \
  --stage $T/stage --version 2.1-beta4 --changes docs/BETA4-ZMIANY.TXT --readme docs/BETA4-CZYTAJ.TXT \
  --extra '\SYSTEM='$T/wz > $T/log 2>&1 || { echo "== obraz: blad"; tail -5 $T/log; } >> $S
R=work/release-beta4
cp $T/ATOS21_beta4_IDE_ACSI.img $R/ && (cd $T && zip -9 -q ATOS21_beta4_IDE_ACSI.img.zip ATOS21_beta4_IDE_ACSI.img) && cp $T/ATOS21_beta4_IDE_ACSI.img.zip $R/
cp docs/BETA4-CZYTAJ.TXT docs/BETA4-ZMIANY.TXT $R/; cp build/bios_mste.bin $R/BIOS_ROM_E00000.bin; cp build/system/ATOSBOOT.PRG build/system/ATOSBIOS.IMG $R/
(cd $R && shasum -a 256 ATOS21_beta4_IDE_ACSI.img ATOS21_beta4_IDE_ACSI.img.zip BIOS_ROM_E00000.bin ATOSBOOT.PRG ATOSBIOS.IMG > SHA256SUMS.txt)
rm -rf $T
rm -f work/RELEASE-TEST.TXT
python3 tools/release_test.py $R/ATOS21_beta4_IDE_ACSI.img > work/release-test.out 2>&1
grep -E "^== |pulpit|WYNIK|informacyjnie" work/release-test.out >> $S
grep -q "WYNIK: PASS" work/RELEASE-TEST.TXT && echo "== obraz beta4: PASS" >> $S || echo "== test obrazu FAIL" >> $S
echo "== $(date '+%F %T') obraz gotowy" >> $S
