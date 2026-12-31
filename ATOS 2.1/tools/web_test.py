#!/usr/bin/env python3
"""WebATOS (WEB.APP), 31.12.2026.  Hatari Aramis + NetUSBee (RTL8019, slirp).
On the Mac: a test web server (tests/, port 8000) and tools/atos_web_proxy.py
(port 8080); the Atari reaches them as 10.0.2.2.
1. Direct HTTP: WEB.CFG START = the sample page and a missing page (404):
   two tabs, both loaded; Ctrl+Tab, scrolling; screenshots.
2. Through the proxy: START = https://example.com/ and the sample page:
   the proxy fetches HTTPS, the Atari gets plain HTTP.
Result: work/WEB-TEST.TXT, screenshots work/atos-shots/release_web_*.png"""
import os, shutil, subprocess, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl, release_test as R
ROOT = os.path.dirname(HERE)
out = []
def log(s):
    print(s, flush=True); out.append(s)
def kd(sym, name, n=6):
    b = atosctl.read_mem(sym, name, n * 4)
    return [int.from_bytes(b[i:i + 4], "big") for i in range(0, n * 4, 4)]
def hook(sym, v):
    atosctl.send(["hatari-debug w $%x 0 0 0 %d" % (sym["kdbg_test_spawn"], v)])

def run(sym, cfg_text, tag, want=2, min_bytes=1500):
    shutil.copyfile(os.path.join(atos_dev.ROOT, "work", "ATOS-TEST.img"), R.IMG)
    cfg = tempfile.mkdtemp(prefix="atos-web-")
    open(os.path.join(cfg, "WEB.CFG"), "w", newline="\r\n").write(cfg_text)
    subprocess.run([sys.executable, os.path.join(HERE, "install_tree.py"), R.IMG, "\\SYSTEM", cfg], check=True, stdout=subprocess.DEVNULL)
    a = R.aramis_args(R.BIOS); i = a.index("--ide-master"); a[i + 2:i + 2] = ["--netusbee", "on"]
    p, stop = R.start(a); res = {}
    try:
        if not atos_dev.wait_desktop(sym, timeout=240): log("  brak pulpitu"); return res
        for _ in range(20):                       # DHCP first
            time.sleep(1)
            if kd(sym, "kdbg_net", 6)[5] == 3: break
        hook(sym, 21)
        k = [0] * 6
        for _ in range(60):
            time.sleep(1); k = kd(sym, "kdbg_appnet")
            if k[3] >= want: break
        time.sleep(3)
        R.shot("web_%s_1" % tag)
        atosctl.send(["hatari-event keydown 29", "sleep 0.2", "hatari-event keypress 15", "sleep 0.2", "hatari-event keyup 29", "sleep 2"])
        R.shot("web_%s_2" % tag)
        atosctl.send(["hatari-event keypress 80", "sleep 0.5", "hatari-event keypress 80", "sleep 0.5", "hatari-event keypress 80", "sleep 1.5"])
        R.shot("web_%s_3_scroll" % tag)
        k = kd(sym, "kdbg_appnet")
        log("  polaczenia %d, wyslane %d B, odebrane %d B, zamkniete %d, DNS %d" % (k[0], k[1], k[2], k[3], k[5]))
        res["loaded"] = k[0] >= 2 and k[3] >= 2 and k[2] > min_bytes
        res["alive"] = atos_dev.wait_desktop(sym, timeout=10) is not False
    finally:
        R.finish(p, stop)
    return res

if __name__ == "__main__":
    sym = atosctl.load_symbols(); allres = {}
    web = subprocess.Popen([sys.executable, "-m", "http.server", "8000", "--bind", "127.0.0.1", "--directory", os.path.join(ROOT, "tests")],
                           stdout=subprocess.DEVNULL, stderr=open(os.path.join(atosctl.WORK, "web-server.log"), "w"))
    plog = os.path.join(atosctl.WORK, "web-proxy.log")
    proxy = subprocess.Popen([sys.executable, os.path.join(HERE, "atos_web_proxy.py"), "8080"], stdout=subprocess.DEVNULL, stderr=open(plog, "w"))
    time.sleep(1)
    try:
        log("== 1: HTTP bez proxy (strona testowa + 404)")
        r = run(sym, "IMAGES=on\nSTART=http://10.0.2.2:8000/web_css.html|http://10.0.2.2:8000/web_img.html|http://10.0.2.2:8000/brak.html\n", "direct", 9, 20000)
        for k, v in r.items(): allres["1_" + k] = v
        srv = open(os.path.join(atosctl.WORK, "web-server.log")).read()
        allres["1_server"] = all(("GET /" + f) in srv for f in ("web_css.html", "web_ext.css", "brak.html", "web_img.html", "logo.png", "photo.jpg", "anim.gif")) and " 404 " in srv
        try:
            import urllib.request
            open(os.path.join(atosctl.WORK, "web-example.html"), "wb").write(urllib.request.urlopen("https://example.com/", timeout=20).read())
        except Exception as e:
            log("  (kopia example.com: %s)" % e)
        log("== 2: przez proxy (https://example.com/)")
        r = run(sym, "PROXY=10.0.2.2:8080\nSTART=https://example.com/|http://127.0.0.1:8000/web_sample.html\n", "proxy")
        for k, v in r.items(): allres["2_" + k] = v
        pl = open(plog).read()
        log("  proxy: " + " | ".join(l for l in pl.splitlines() if "GET" in l)[:300])
        allres["2_https"] = "https://example.com/" in pl and '" 200 ' in pl
        log("== 3: HTTPS z Atari (TLS, BearSSL), bez proxy: example.com, wikipedia.org")
        r = run(sym, "START=https://example.com/|https://en.wikipedia.org/wiki/Atari_ST\n", "tls", 2, 20000)
        for k, v in r.items(): allres["3_" + k] = v
    finally:
        web.terminate(); proxy.terminate()
    for k in sorted(allres): log("  %-12s %s" % (k, "OK" if allres[k] else "BLAD"))
    ok = len(allres) == 8 and all(allres.values())
    log("WYNIK: " + ("PASS" if ok else "FAIL"))
    open(os.path.join(atosctl.WORK, "WEB-TEST.TXT"), "w").write("\n".join(out) + "\n")
