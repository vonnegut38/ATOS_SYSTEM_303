#!/bin/zsh
# prawdziwe strony w WebATOS (Hatari) przez proxy. Wynik: work/WEB-SHOW.TXT + zrzuty.
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
pkill -f 'atos_web_proxy.py 8080'; sleep 1
{ gmake TOS=1 -j8 && bash tools/mk_test_image.sh; } > work/web-build.out 2>&1 || { echo BUILD FAIL > work/web-show.out; exit 1; }
python3 tools/web_show.py > work/web-show.out 2>&1
