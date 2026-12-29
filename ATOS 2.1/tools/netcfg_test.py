#!/usr/bin/env python3
"""Konfiguracja TCP/IP (NET.CFG, NETWORK.APP), 29.12.2026.  Hatari Aramis z
--netusbee on (RTL8019 + libslirp).
1. Start ze stalym adresem z \\SYSTEM\\NET.CFG (DHCP=0, 10.0.2.20) - NET.SYS
   ma go uzyc bez DHCP; ping i TCP echo dzialaja.
2. NETWORK.APP (hak 18): zrzuty obu stron okna.
3. Hak 19: NET.CFG = DHCP i "zastosuj" jak w NETWORK.APP (ATOS_CALL_NET 1) -
   bez restartu adres ma przyjsc z DHCP (10.0.2.15).
Wynik: work/NETCFG-TEST.TXT, zrzuty work/atos-shots/release_netcfg_*.png"""
import os, shutil, socket, subprocess, sys, tempfile, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl, release_test as R
out = []
def log(s):
    print(s, flush=True); out.append(s)
def ip(v): return "%d.%d.%d.%d" % (v >> 24 & 255, v >> 16 & 255, v >> 8 & 255, v & 255)
def echo_server(stop):
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("127.0.0.1", 4446)); s.listen(4); s.settimeout(0.5)
    while not stop.is_set():
        try: c, _ = s.accept()
        except socket.timeout: continue
        c.settimeout(30)
        try:
            while True:
                d = c.recv(4096)
                if not d: break
                c.sendall(d)
        except Exception: pass
        c.close()
    s.close()
def kd(sym, name, n=16):
    b = atosctl.read_mem(sym, name, n * 4)
    return [int.from_bytes(b[i:i + 4], "big") for i in range(0, n * 4, 4)]
def hook(sym, v):
    atosctl.send(["hatari-debug w $%x 0 0 0 %d" % (sym["kdbg_test_spawn"], v)])

if __name__ == "__main__":
    sym = atosctl.load_symbols(); res = {}
    stop_echo = threading.Event(); threading.Thread(target=echo_server, args=(stop_echo,), daemon=True).start()
    shutil.copyfile(os.path.join(atos_dev.ROOT, "work", "ATOS-TEST.img"), R.IMG)
    cfg = tempfile.mkdtemp(prefix="atos-netcfg-")
    open(os.path.join(cfg, "NET.CFG"), "w", newline="\r\n").write(
        "DHCP=0\nIP=10.0.2.20\nMASK=255.255.255.0\nGW=10.0.2.2\nDNS=10.0.2.3\nHOSTNAME=MEGAST\n")
    subprocess.run([sys.executable, os.path.join(HERE, "install_tree.py"), R.IMG, "\\SYSTEM", cfg], check=True,
                   stdout=subprocess.DEVNULL)
    a = R.aramis_args(R.BIOS); i = a.index("--ide-master"); a[i + 2:i + 2] = ["--netusbee", "on"]
    log("== 060 + Radeon 9000 + NetUSBee (RTL8019, slirp), NET.CFG: staly adres 10.0.2.20")
    p, stop = R.start(a)
    try:
        if atos_dev.wait_desktop(sym, timeout=240):
            time.sleep(3); k = kd(sym, "kdbg_net")
            log("  po starcie: DHCP stan %d, IP %s maska %s brama %s DNS %s" % (k[5], ip(k[1]), ip(k[2]), ip(k[3]), ip(k[4])))
            res["static"] = k[5] == 0 and k[1] == 0x0a000214 and k[2] == 0xffffff00 and k[3] == 0x0a000202
            hook(sym, 16); time.sleep(30); k = kd(sym, "kdbg_net")
            log("  ping 10.0.2.2: %s, TCP echo: wynik %x, %d z 20000 B" % ("OK" if k[8] else "BRAK", k[9], k[10]))
            res["static_traffic"] = k[8] > 0 and k[9] == 1 and k[10] == 20000
            hook(sym, 18); time.sleep(6); R.shot("netcfg_1_tcpip")
            atosctl.send(["hatari-event keypress 60", "sleep 2"]); R.shot("netcfg_2_share")
            atosctl.send(["hatari-event keypress 59", "sleep 1", "hatari-event keypress 1", "sleep 2"])
            hook(sym, 19)
            for _ in range(15):
                time.sleep(2); k = kd(sym, "kdbg_net")
                if k[5] == 3: break
            f = kd(sym, "kdbg_netfs", 8)
            log("  po zastosowaniu DHCP (bez restartu): wynik %x, DHCP stan %d, IP %s brama %s" % (f[7], k[5], ip(k[1]), ip(k[3])))
            res["dhcp_apply"] = f[7] & 0x80000000 == 0 and (f[7] & 1) and k[5] == 3 and k[1] == 0x0a00020f
            hook(sym, 18); time.sleep(6); R.shot("netcfg_3_dhcp")
    finally:
        R.finish(p, stop); stop_echo.set()
    for key in ("static", "static_traffic", "dhcp_apply"):
        log("  %-15s %s" % (key, "OK" if res.get(key) else "BLAD"))
    ok = all(res.get(k) for k in ("static", "static_traffic", "dhcp_apply"))
    log("WYNIK: " + ("PASS" if ok else "FAIL"))
    open(os.path.join(atosctl.WORK, "NETCFG-TEST.TXT"), "w").write("\n".join(out) + "\n")
