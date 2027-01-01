#!/bin/zsh
# Obraz karty CF beta5 (z WebATOS): budowa z aktualnego build/, potem test w Hatari
# (tools/release_test.py).  Bez commita.  Wynik: work/BETA5-IMAGE.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
S=work/BETA5-IMAGE.TXT; R=work/release-beta5; mkdir -p $R
echo "== $(date '+%F %T') start" > $S
gmake TOS=1 -j8 > work/beta5-build.out 2>&1 || { echo "== build FAIL" >> $S; exit 1; }
python3 tools/mk_release_image.py --source ../ATOS_AKTUALNY/ATOS.img --build build \
  --out $R/ATOS21_beta5_IDE_ACSI.img --stage ${TMPDIR:-/tmp}/atos-beta5-stage --version 2.1-beta5 \
  --changes docs/BETA5-ZMIANY.TXT --readme docs/BETA5-CZYTAJ.TXT > work/beta5-image.out 2>&1 || { echo "== obraz FAIL" >> $S; exit 1; }
grep -E "WYNIK|GOTOWE" work/beta5-image.out >> $S
cp build/bios_mste.bin $R/BIOS_ROM_E00000.bin
cp build/system/ATOSBOOT.PRG build/system/ATOSBIOS.IMG docs/BETA5-CZYTAJ.TXT docs/BETA5-ZMIANY.TXT $R/
(cd $R && zip -9 -q -FS ATOS21_beta5_IDE_ACSI.img.zip ATOS21_beta5_IDE_ACSI.img \
  && shasum -a 256 ATOS21_beta5_IDE_ACSI.img ATOS21_beta5_IDE_ACSI.img.zip BIOS_ROM_E00000.bin ATOSBOOT.PRG ATOSBIOS.IMG > SHA256SUMS.txt)
echo "== obraz gotowy, test" >> $S
rm -f work/RELEASE-TEST.TXT
python3 tools/release_test.py $R/ATOS21_beta5_IDE_ACSI.img > work/release-test.out 2>&1
cat work/release-test.out >> $S
echo "== $(date '+%F %T') koniec" >> $S
