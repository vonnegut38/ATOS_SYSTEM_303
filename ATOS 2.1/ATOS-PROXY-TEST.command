#!/bin/zsh
# Proxy z upraszczaniem na prawdziwych stronach (z tego Maca).  Wynik: work/PROXY-TEST.TXT,
# strony w work/simplify/, podglad silnikiem przegladarki Atari (PPM) obok.
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
S=work/PROXY-TEST.TXT; D=work/simplify; mkdir -p $D build/tests
echo "== $(date '+%F %T') start" > $S
python3 tests/web_simplify_test.py >> $S 2>&1
python3 -c 'import PIL; print("Pillow", PIL.__version__)' >> $S 2>&1
cc -std=c11 -O1 -Iinclude -o build/tests/web_host tests/web_host.c system/web_html.c system/web_render.c system/web_css.c system/web_img.c >> $S 2>&1
pkill -f 'atos_web_proxy.py 8099'; sleep 1
python3 tools/atos_web_proxy.py 8099 2> $D/proxy.log > /dev/null &
P=$!
sleep 1
for u in www.onet.pl wiadomosci.onet.pl www.wp.pl 'www.ebay.com/sch/i.html?_nkw=atari+mega+st' allegro.pl; do
  n=${u%%/*}
  curl -s --max-time 90 -x http://127.0.0.1:8099 -o $D/$n.html -w "$u: %{http_code} %{size_download} B %{time_total} s\n" "http://$u" >> $S 2>&1
  curl -s --max-time 90 -x http://127.0.0.1:8099 -o $D/$n.raw "http://$u$([[ $u == *\?* ]] && echo '&' || echo '?')atos_raw=1"
  build/tests/web_host $D/$n.html $D/$n.ppm >> $S 2>&1
done
kill $P
grep -E "uproszcz|nieudane|GET" $D/proxy.log | grep -v "png\|jpg\|webp" >> $S
echo "== $(date '+%F %T') koniec" >> $S
