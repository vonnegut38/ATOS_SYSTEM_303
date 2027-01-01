#!/usr/bin/env python3
"""Real sites in WebATOS (Hatari) through tools/atos_web_proxy.py, to look at.
    python3 tools/web_show.py [url ...]
Needs the network and work/ATOS-TEST.img.  Result: work/WEB-SHOW.TXT and
work/atos-shots/release_web_show<N>_1.png, _3_scroll.png"""
import os, shutil, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atosctl, web_test as W

urls = sys.argv[1:] or ["https://www.onet.pl/", "https://wiadomosci.onet.pl/"]
sym = atosctl.load_symbols()
plain_shot = W.R.shot
def patient_shot(name):                          # give the pictures time; then look further down
    if name.endswith("_1"):
        time.sleep(20)
    plain_shot(name)
    if name.endswith("_3_scroll"):
        for _ in range(14):
            atosctl.send(["hatari-event keypress 80", "sleep 0.4"])
        time.sleep(3)
        plain_shot(name[:-len("_3_scroll")] + "_4_more")
W.R.shot = patient_shot
plog = os.path.join(atosctl.WORK, "web-proxy.log")
proxy = subprocess.Popen([sys.executable, os.path.join(HERE, "atos_web_proxy.py"), "8080"],
                         stdout=subprocess.DEVNULL, stderr=open(plog, "w"))
time.sleep(1)
try:
    for n, u in enumerate(urls, 1):
        W.log("== %d: %s" % (n, u))
        W.log("  %s" % W.run(sym, "IMAGES=on\nPROXY=10.0.2.2:8080\nSTART=%s\n" % u, "show%d" % n, 1, 3000))
        for part in ("1", "3_scroll", "4_more"):          # the shots land in /tmp (space in the path)
            shot = atosctl.shot("release_web_show%d_%s" % (n, part))[1]
            shutil.copy(shot, os.path.join(atosctl.WORK, "web-show-%d-%s.png" % (n, part)))
finally:
    proxy.terminate()
W.log("\n".join(l for l in open(plog).read().splitlines() if "uproszcz" in l or "nieudane" in l))
open(os.path.join(atosctl.WORK, "WEB-SHOW.TXT"), "w").write("\n".join(W.out) + "\n")
