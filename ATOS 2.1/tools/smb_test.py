#!/usr/bin/env python3
"""Dysk N: przez SMB2 (SMB.SYS na NET.SYS), 29.12.2026.  Hatari Aramis z
--netusbee on (RTL8019 + libslirp).  Na Macu dziala serwer SMB impacket na
127.0.0.1:4445 (dla ATOS: 10.0.2.2:4445), udzial ATARI, uzytkownik atari,
logowanie NTLMv2, podpisy HMAC-SHA256.  Hak kdbg_test_spawn 17: zapis, stat,
odczyt, lista, BIG.BIN 100000 B, write_at, mkdir, move, delete.
Wynik: work/SMB-TEST.TXT"""
import os, shutil, subprocess, sys, threading, time, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl, release_test as R
out = []
def log(s):
    print(s, flush=True); out.append(s)
PASSWORD = "Atari-1985"

def smb_server(share):
    from impacket import smbserver, ntlm
    srv = smbserver.SimpleSMBServer(listenAddress="127.0.0.1", listenPort=4445)
    srv.addShare("ATARI", share, "ATOS test")
    srv.setSMB2Support(True)
    srv.addCredential("atari", 1000, "aad3b435b51404eeaad3b435b51404ee", ntlm.compute_nthash(PASSWORD).hex())
    srv.setSMBChallenge("")
    srv.setLogFile(os.path.join(atosctl.WORK, "smb-server.log"))
    srv.start()

def kd(sym, name, n=16):
    b = atosctl.read_mem(sym, name, n * 4)
    return [int.from_bytes(b[i:i + 4], "big") for i in range(0, n * 4, 4)]

if __name__ == "__main__":
    sym = atosctl.load_symbols(); ok = False
    share = tempfile.mkdtemp(prefix="atos-smb-")
    big = bytes(((i * 13 + (i >> 9)) & 255) for i in range(100000))
    open(os.path.join(share, "BIG.BIN"), "wb").write(big)
    open(os.path.join(share, "Long file name.txt"), "w").write("dlugie nazwy -> 8.3\n")
    os.mkdir(os.path.join(share, "EMPTY"))
    threading.Thread(target=smb_server, args=(share,), daemon=True).start()
    time.sleep(1)
    shutil.copyfile(os.path.join(atos_dev.ROOT, "work", "ATOS-TEST.img"), R.IMG)
    cfg = tempfile.mkdtemp(prefix="atos-smbcfg-")
    open(os.path.join(cfg, "SMB.CFG"), "w", newline="\r\n").write(
        "# dysk N: - udzial SMB\nSERVER=10.0.2.2\nPORT=4445\nSHARE=ATARI\nUSER=atari\nPASSWORD=%s\nDOMAIN=\n" % PASSWORD)
    subprocess.run([sys.executable, os.path.join(HERE, "install_tree.py"), R.IMG, "\\SYSTEM", cfg], check=True,
                   stdout=subprocess.DEVNULL)
    a = R.aramis_args(R.BIOS); i = a.index("--ide-master"); a[i + 2:i + 2] = ["--netusbee", "on"]
    log("== 060 + Radeon 9000 + NetUSBee (RTL8019, slirp) + serwer SMB impacket 10.0.2.2:4445")
    p, stop = R.start(a)
    try:
        if atos_dev.wait_desktop(sym, timeout=240):
            n = kd(sym, "kdbg_net")
            for _ in range(15):
                if n[5] == 3: break
                time.sleep(2); n = kd(sym, "kdbg_net")
            f = kd(sym, "kdbg_netfs", 8)
            log("  DHCP stan %d; SMB.SYS zaladowany %d" % (n[5], f[0]))
            atosctl.send(["hatari-debug w $%x 0 0 0 17" % sym["kdbg_test_spawn"]])
            k = kd(sym, "kdbg_smbt")
            for _ in range(60):
                time.sleep(2); k = kd(sym, "kdbg_smbt")
                if k[0] == 7: break
            f = kd(sym, "kdbg_netfs", 8)
            log("  etap %d; zapis %x, stat %d B, odczyt zgodny %d" % (k[0], k[1], k[2], k[3]))
            log("  lista: %d wpisow, ATOSTEST.TXT %d, dluga nazwa jako 8.3 %d" % (k[4], k[5], k[6]))
            log("  BIG.BIN: %d z 100000 bajtow zgodnych" % k[7])
            log("  write_at %d B, mkdir %x, move %x (stary znikl %d), delete pliku %x, delete katalogu %x" % (
                k[8], k[9], k[10], k[13], k[11], k[12]))
            log("  SMB.SYS: zadan %d, bledow %d, polaczen %d, czytano %d B, pisano %d B, ostatni wynik %d" % (
                f[1], f[2], f[3], f[4], f[5], f[6] - (1 << 32) if f[6] >> 31 else f[6]))
            moved = os.path.join(share, "NEWDIR", "MOVED.TXT")
            host_ok = False
            if os.path.exists(moved):
                d = open(moved, "rb").read()
                exp = bytearray((i * 7 + 3) & 255 for i in range(3000)); exp[100:110] = b"ABCDEFGHIJ"
                host_ok = d == bytes(exp)
            log("  po stronie Maca: NEWDIR/MOVED.TXT %s, EMPTY usuniety %s, GONE.TXT usuniety %s" % (
                "zgodny" if host_ok else "BRAK/ROZNY", not os.path.exists(os.path.join(share, "EMPTY")),
                not os.path.exists(os.path.join(share, "NEWDIR", "GONE.TXT"))))
            ok = (k[0] == 7 and k[1] == 0x100 and k[2] == 3000 and k[3] == 1 and k[5] and k[6] and
                  k[7] == 100000 and k[8] == 10 and k[9] == 0x100 and k[10] == 0x100 and k[13] == 1 and
                  k[11] == 0x100 and k[12] == 0x100 and host_ok)
    finally:
        R.finish(p, stop)
    log("WYNIK: " + ("PASS" if ok else "FAIL"))
    open(os.path.join(atosctl.WORK, "SMB-TEST.TXT"), "w").write("\n".join(out) + "\n")
