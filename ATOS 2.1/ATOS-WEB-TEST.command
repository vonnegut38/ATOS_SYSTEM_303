#!/bin/zsh
# WebATOS (WEB.APP): testy na hoscie, build, obraz testowy, test w Hatari. Wynik: work/WEB-ALL.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
S=work/WEB-ALL.TXT
echo "== $(date '+%F %T') start" > $S
mkdir -p build/tests
cc -std=c11 -O1 -Wall -Wextra -Iinclude -o build/tests/web_http_test tests/web_http_test.c system/web_http.c system/web_render.c >> $S 2>&1 && build/tests/web_http_test >> $S 2>&1
cc -std=c11 -O1 -Wall -Iinclude -o build/tests/web_host tests/web_host.c system/web_html.c system/web_render.c system/web_css.c system/web_img.c >> $S 2>&1 && build/tests/web_host tests/web_sample.html work/web_sample.ppm >> $S 2>&1 && build/tests/web_host tests/web_css.html work/web_css.ppm >> $S 2>&1 && build/tests/web_host tests/web_img.html work/web_img.ppm >> $S 2>&1
gmake TOS=1 -j8 > work/web-build.out 2>&1; RC=$?; echo "build rc $RC" >> $S; [[ $RC == 0 ]] || { echo "== build FAIL" >> $S; exit 1; }
grep -E " error|Error [0-9]|undefined|overflow" work/web-build.out | head -20 >> $S
m68k-elf-objdump -d build/system/web/web_ecv.o 2>/dev/null | grep -m4 "mulu" >> $S; ls -la build/system/WEB.APP >> $S 2>&1 || { echo "== brak WEB.APP" >> $S; exit 1; }
bash tools/mk_test_image.sh >> $S 2>&1
python3 tools/web_test.py > work/web-test.out 2>&1
cat work/web-test.out >> $S
echo "== $(date '+%F %T') koniec" >> $S
if grep -q "WYNIK: PASS" work/web-test.out; then
  ./ATOS-COMMIT.command > /dev/null 2>&1; tail -2 work/COMMIT.TXT >> $S
else echo "== test FAIL - bez commita" >> $S; fi
