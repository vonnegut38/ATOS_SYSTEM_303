#!/usr/bin/env python3
"""Siec przez NetUSBee (RTL8019 + NET.SYS), 29.12.2026.  Hatari Aramis z
--netusbee on (RTL8019 + libslirp: siec 10.0.2.x, host = 10.0.2.2, DNS 10.0.2.3).
Na Macu dziala serwer echo TCP na porcie 4446.  Test: DHCP, ping 10.0.2.2,
TCP echo 20000 bajtow (hak kdbg_test_spawn 16).  Wynik: work/NET-TEST.TXT"""
import os, shutil, socket, sys, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl, release_test as R
out = []
def log(s):
    print(s, flush=True); out.append(s)
def ip(v): return "%d.%d.%d.%d" % (v >> 24 & 255, v >> 16 & 255, v >> 8 & 255, v & 255)
ECHO = {"conns": 0, "bytes": 0}
def echo_server(stop):
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("127.0.0.1", 4446)); s.listen(4); s.settimeout(0.5)
    while not stop.is_set():
        try: c, _ = s.accept()
        except socket.timeout: continue
        ECHO["conns"] += 1; c.settimeout(30)
        try:
            while True:
                d = c.recv(4096)
                if not d: break
                ECHO["bytes"] += len(d); c.sendall(d)
        except Exception: pass
        c.close()
    s.close()
def kdbg(sym):
    b = atosctl.read_mem(sym, "kdbg_net", 64)
    return [int.from_bytes(b[i:i + 4], "big") for i in range(0, 64, 4)]

if __name__ == "__main__":
    sym = atosctl.load_symbols(); ok = False
    stop_echo = threading.Event(); threading.Thread(target=echo_server, args=(stop_echo,), daemon=True).start()
    shutil.copyfile(os.path.join(atos_dev.ROOT, "work", "ATOS-TEST.img"), R.IMG)
    a = R.aramis_args(R.BIOS); i = a.index("--ide-master"); a[i + 2:i + 2] = ["--netusbee", "on"]
    log("== 060 + Radeon 9000 + NetUSBee (RTL8019, slirp)")
    p, stop = R.start(a)
    try:
        if atos_dev.wait_desktop(sym, timeout=240):
            k = kdbg(sym)
            for _ in range(15):
                if k[5] == 3: break
                time.sleep(2); k = kdbg(sym)
            log("  NET.SYS: zaladowany %d, DHCP stan %d, IP %s maska %s brama %s DNS %s, MAC %08x%04x" % (
                k[0], k[5], ip(k[1]), ip(k[2]), ip(k[3]), ip(k[4]), k[6], k[7]))
            log("  ramki: wyslane %d, odebrane %d" % (k[12], k[13]))
            atosctl.send(["hatari-debug w $%x 0 0 0 16" % sym["kdbg_test_spawn"]]); time.sleep(40)
            k = kdbg(sym)
            log("  ping 10.0.2.2: %s" % ("odpowiedz po %d taktach" % (k[8] - 1) if k[8] else "BRAK"))
            log("  DNS (adres z kropkami): %s" % ip(k[11]))
            log("  TCP echo: wynik %x, odebrano %d z 20000 bajtow; serwer: polaczen %d, bajtow %d" % (k[9], k[10], ECHO["conns"], ECHO["bytes"]))
            log("  ramki: wyslane %d, odebrane %d, retransmisje TCP %d, etap testu %d" % (k[12], k[13], k[14], k[15]))
            ok = k[5] == 3 and k[1] == 0x0a00020f and k[8] > 0 and k[9] == 1 and k[10] == 20000
    finally:
        R.finish(p, stop); stop_echo.set()
    log("WYNIK: " + ("PASS" if ok else "FAIL"))
    open(os.path.join(atosctl.WORK, "NET-TEST.TXT"), "w").write("\n".join(out) + "\n")
