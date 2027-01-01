#!/usr/bin/env python3
"""WebATOS (WEB.APP), 31.12.2026.  Hatari Aramis + NetUSBee (RTL8019, slirp).
On the Mac: a test web server (tests/, port 8000) and tools/atos_web_proxy.py
(port 8080); the Atari reaches them as 10.0.2.2.
1. Direct HTTP: WEB.CFG START = the sample page and a missing page (404):
   two tabs, both loaded; Ctrl+Tab, scrolling; screenshots.
2. Through the proxy: START = https://example.com/ and the sample page:
   the proxy fetches HTTPS, the Atari gets plain HTTP.
Result: work/WEB-TEST.TXT, screenshots work/atos-shots/release_web_*.png"""
import os, shutil, struct, subprocess, sys, tempfile, time, zlib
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

def pixels(path):
    """rows of an 8-bit RGB PNG (a Hatari screenshot)"""
    d = open(path, "rb").read(); i = 8; z = b""
    while i < len(d):
        n = struct.unpack(">I", d[i:i + 4])[0]; t = d[i + 4:i + 8]; body = d[i + 8:i + 8 + n]; i += 12 + n
        if t == b"IHDR":
            w, h, depth, color = struct.unpack(">IIBB", body[:10]); assert depth == 8 and color == 2
        elif t == b"IDAT": z += body
    raw = zlib.decompress(z); stride = w * 3; prev = bytearray(stride); rows = []
    for y in range(h):
        f = raw[y * (stride + 1)]; cur = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for x in range(stride):
            a = cur[x - 3] if x >= 3 else 0; b = prev[x]; c = prev[x - 3] if x >= 3 else 0
            if f == 1: cur[x] = (cur[x] + a) & 255
            elif f == 2: cur[x] = (cur[x] + b) & 255
            elif f == 3: cur[x] = (cur[x] + (a + b) // 2) & 255
            elif f == 4:
                q = a + b - c; pa, pb, pc = abs(q - a), abs(q - b), abs(q - c)
                cur[x] = (cur[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(cur); prev = cur
    return rows

def black_part(path):
    """share of black pixels in the page area: an unloaded page is black"""
    rows = pixels(path)[100:550]
    return sum(max(r[3 * x:3 * x + 3]) < 16 for r in rows for x in range(30, 760)) / (len(rows) * 730)

def differ_part(p1, p2):
    """share of different pixels in tab title, address and page area"""
    a = pixels(p1)[48:550]; b = pixels(p2)[48:550]
    return sum(r[3 * x:3 * x + 3] != q[3 * x:3 * x + 3] for r, q in zip(a, b) for x in range(30, 760)) / (len(a) * 730)

def run(sym, cfg_text, tag, want=2, min_bytes=1500, cpu=6):
    shutil.copyfile(os.path.join(atos_dev.ROOT, "work", "ATOS-TEST.img"), R.IMG)
    cfg = tempfile.mkdtemp(prefix="atos-web-")
    open(os.path.join(cfg, "WEB.CFG"), "w", newline="\r\n").write(cfg_text)
    subprocess.run([sys.executable, os.path.join(HERE, "install_tree.py"), R.IMG, "\\SYSTEM", cfg], check=True, stdout=subprocess.DEVNULL)
    a = R.aramis_args(R.BIOS); i = a.index("--ide-master"); a[i + 2:i + 2] = ["--netusbee", "on"]
    if cpu != 6:                                  # 68030 (TF536): 64-bit MULU.L, the other TLS arithmetic
        a[a.index("--cpulevel") + 1] = str(cpu); a[a.index("--fpu") + 1] = "68882"
    p, stop = R.start(a); res = {}
    try:
        if not atos_dev.wait_desktop(sym, timeout=240): log("  brak pulpitu"); return res
        for _ in range(20):                       # DHCP first
            time.sleep(1)
            if kd(sym, "kdbg_net", 6)[5] == 3: break
        hook(sym, 21)
        # loaded = at least `want` connections closed, none still open, nothing new for 12 s
        # (one closed connection is not enough: the server may cut it and the browser reconnects)
        k = [0] * 6; last = None; still = 0; t0 = time.time()
        while time.time() - t0 < 300:
            time.sleep(1); k = kd(sym, "kdbg_appnet")
            cur = (k[0], k[2], k[3])
            if cur != last:                       # wall clock against the Atari's clock (Hatari may be slower)
                log("    zegar %5.1f s, takty Atari %d: otwarte %d, zamkniete %d, wyslane %d, odebrane %d"
                    % (time.time() - t0, kd(sym, "kernel_timer_ticks", 1)[0], k[0], k[3], k[1], k[2]))
            still = still + 1 if cur == last else 0; last = cur
            if k[3] >= want and k[3] >= k[0] and still >= 12: break
        log("  koniec ladowania po %d s (otwarte %d, zamkniete %d)" % (time.time() - t0, k[0], k[3]))
        time.sleep(3)
        R.shot("web_%s_1" % tag)
        atosctl.send(["hatari-event keydown 29", "sleep 0.2", "hatari-event keypress 15", "sleep 0.2", "hatari-event keyup 29", "sleep 2"])
        R.shot("web_%s_2" % tag)
        atosctl.send(["hatari-event keypress 80", "sleep 0.5", "hatari-event keypress 80", "sleep 0.5", "hatari-event keypress 80", "sleep 1.5"])
        R.shot("web_%s_3_scroll" % tag)
        k = kd(sym, "kdbg_appnet")
        log("  polaczenia %d, wyslane %d B, odebrane %d B, zamkniete %d, DNS %d" % (k[0], k[1], k[2], k[3], k[5]))
        res["loaded"] = k[0] >= min(want, 2) and k[3] >= min(want, 2) and k[2] > min_bytes
        b = black_part(atosctl.shot("release_web_%s_1" % tag)[1])
        log("  czern w obszarze strony: %d%%" % (100 * b))
        res["loaded"] = res["loaded"] and b < 0.6
        res["alive"] = atos_dev.wait_desktop(sym, timeout=10) is not False
    finally:
        R.finish(p, stop)
    return res

if __name__ == "__main__":
    sym = atosctl.load_symbols(); allres = {}
    if os.path.exists(os.path.join(atosctl.WORK, "web-only030")):
        log("== tylko 68030 (diagnostyka)")
        run(sym, "START=https://example.com/\n", "tls030", 1, 4500, cpu=3)
        log("WYNIK: FAIL (tylko diagnostyka)"); sys.exit(0)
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
        log("== 3: HTTPS z Atari (TLS, BearSSL), bez proxy, 68060: example.com")
        for host in ("example.com", "en.wikipedia.org"):     # what the servers send (for diagnosis)
            try:
                d = subprocess.run("openssl s_client -connect %s:443 -servername %s -tls1_2 -cipher ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-CHACHA20-POLY1305:ECDHE-ECDSA-AES128-GCM-SHA256:ECDHE-RSA-AES128-GCM-SHA256 -showcerts </dev/null 2>&1 | grep -E 's:|i:|a:PKEY|v:NotAfter|Server Temp Key|Cipher is|Peer signature'" % (host, host),
                                   shell=True, capture_output=True, text=True, timeout=20).stdout
                log("  [%s] " % host + " | ".join(l.strip() for l in d.splitlines())[:900])
            except Exception as e:
                log("  (openssl %s: %s)" % (host, e))
        r = run(sym, "START=https://example.com/\n", "tls", 1, 4500)
        for k, v in r.items(): allres["3_" + k] = v
        log("== 4: HTTPS z Atari, 68060: wikipedia.org")
        r = run(sym, "START=https://en.wikipedia.org/wiki/Atari_ST\n", "tls2", 1, 20000)
        for k, v in r.items(): allres["4_" + k] = v
        log("== 5: HTTPS z Atari na 68030 (TF536): example.com")
        r = run(sym, "START=https://example.com/\n", "tls030", 1, 4500, cpu=3)
        for k, v in r.items(): allres["5_" + k] = v
        # the 68030 must show the same page as the 68060 did (not an error page)
        d = differ_part(atosctl.shot("release_web_tls_1")[1], atosctl.shot("release_web_tls030_1")[1])
        log("  roznica obrazu 68030 / 68060: %.1f%%" % (100 * d))
        allres["5_same"] = d < 0.01
    finally:
        web.terminate(); proxy.terminate()
    for k in sorted(allres): log("  %-12s %s" % (k, "OK" if allres[k] else "BLAD"))
    ok = len(allres) == 13 and all(allres.values())
    log("WYNIK: " + ("PASS" if ok else "FAIL"))
    open(os.path.join(atosctl.WORK, "WEB-TEST.TXT"), "w").write("\n".join(out) + "\n")
