#!/bin/zsh
# Test regresji obrazu beta4 (A 030+ET4000, B/C 060+Radeon, D EmuTOS+TF536), potem commit+push
# kodu (work/commit.list) - tylko gdy test PASS.  Wynik: work/RELEASE-TEST.TXT, work/COMMIT.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
rm -f work/RELEASE-TEST.TXT
python3 tools/release_test.py work/release-beta4/ATOS21_beta4_IDE_ACSI.img > work/release-test.out 2>&1
if grep -q "WYNIK: PASS" work/RELEASE-TEST.TXT; then ./ATOS-COMMIT.command; else echo "TEST FAIL - bez commita" > work/COMMIT.TXT; fi
