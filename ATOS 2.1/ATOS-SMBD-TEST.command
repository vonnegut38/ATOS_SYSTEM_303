#!/bin/zsh
# Udostepnianie dla Windows (SMBD.SYS) - wszystko po kolei, wyniki w work/:
#  1. Hatari Aramis (NetUSBee + przekierowanie 44500->445)       work/hatari-build.out
#  2. testy: SMBD, siec, dysk N:, okno NETWORK                   work/*-test.out, *-TEST.TXT
#  3. gdy wszystkie PASS: obraz beta4 + test obrazu (A/B/C/D)      work/release-beta4/, RELEASE-TEST.TXT
#  4. gdy test obrazu PASS: commit + push (work/commit.list)      work/COMMIT.TXT
# Podsumowanie: work/SMBD-ALL.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
S=work/SMBD-ALL.TXT
echo "== $(date '+%F %T') start" > $S
./ATOS-HATARI-BUILD.command >/dev/null 2>&1
grep -q "== BUILD OK" work/hatari-build.out && grep -q slirp work/hatari-build.out || { echo "HATARI BUILD FAILED" >> $S; exit 1; }
bash tools/mk_test_image.sh >> $S 2>&1
ALL=1
for t in smbd net smb netcfg; do
  python3 tools/${t}_test.py > work/${t}-test.out 2>&1
  R=$(grep "^WYNIK" work/${t}-test.out | tail -1); echo "$t: $R" >> $S
  [[ "$R" == *PASS* ]] || ALL=0
done
[[ $ALL == 1 ]] || { echo "== testy nie przeszly - bez obrazu i commita" >> $S; exit 1; }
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
grep -q "WYNIK: PASS" work/RELEASE-TEST.TXT || { echo "== test obrazu FAIL - bez commita" >> $S; exit 1; }
./ATOS-COMMIT.command > /dev/null 2>&1
tail -2 work/COMMIT.TXT >> $S
echo "== $(date '+%F %T') koniec" >> $S
