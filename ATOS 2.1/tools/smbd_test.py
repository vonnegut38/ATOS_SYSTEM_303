#!/usr/bin/env python3
"""Udostepnianie dla Windows (SMBD.SYS), 30.12.2026.  Hatari Aramis z
--netusbee on (RTL8019 + libslirp); slirp przekierowuje 127.0.0.1:44500 Maca
na port 445 Atari (10.0.2.15).  \\SYSTEM\\SMBD.CFG: udzial ATARI = C:\\USERS,
uzytkownik atari.  Klient: impacket (jak Windows: SMB2, NTLMv2, SPNEGO).
Sprawdza: zle haslo odrzucone, lista, odczyt 100000 B, zapis 60000 B i
odczyt z powrotem, mkdir, zmiana nazwy, kasowanie, dlugie nazwy (VFAT),
potem fsck obrazu.  Wynik: work/SMBD-TEST.TXT"""
import io, os, shutil, subprocess, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl, release_test as R
out = []
def log(s):
    print(s, flush=True); out.append(s)
PW = "Atari-1985"
res = {}
def ok(k, v, extra=""):
    res[k] = bool(v); log("  %-28s %s %s" % (k, "OK" if v else "BLAD", extra))

if __name__ == "__main__":
    from impacket.smbconnection import SMBConnection, SessionError
    sym = atosctl.load_symbols()
    shutil.copyfile(os.path.join(atos_dev.ROOT, "work", "ATOS-TEST.img"), R.IMG)
    cfg = tempfile.mkdtemp(prefix="atos-smbd-"); doc = tempfile.mkdtemp(prefix="atos-smbd-doc-")
    open(os.path.join(cfg, "SMBD.CFG"), "w", newline="\r\n").write(
        "ENABLE=1\nNAME=ATARI\nPATH=C:\\USERS\nREADONLY=0\nUSER=atari\nPASSWORD=%s\n" % PW)
    big = bytes(((i * 13 + (i >> 9)) & 255) for i in range(100000))
    open(os.path.join(doc, "BIG.BIN"), "wb").write(big)
    for d, src in (("\\SYSTEM", cfg), ("\\USERS\\DOCUMENT", doc)):
        subprocess.run([sys.executable, os.path.join(HERE, "install_tree.py"), R.IMG, d, src], check=True, stdout=subprocess.DEVNULL)
    a = R.aramis_args(R.BIOS); i = a.index("--ide-master"); a[i + 2:i + 2] = ["--netusbee", "on"]
    log("== 060 + Radeon 9000 + NetUSBee, udzial \\\\MEGAST\\ATARI = C:\\USERS, klient impacket przez 127.0.0.1:44500")
    p, stop = R.start(a)
    try:
        if atos_dev.wait_desktop(sym, timeout=240):
            for _ in range(20):
                k = [int.from_bytes(atosctl.read_mem(sym, "kdbg_net", 64)[j:j + 4], "big") for j in range(0, 64, 4)]
                if k[5] == 3: break
                time.sleep(2)
            sm = [int.from_bytes(atosctl.read_mem(sym, "kdbg_smbd", 32)[j:j + 4], "big") for j in range(0, 32, 4)]
            log("  DHCP stan %d, SMBD.SYS zaladowany %d" % (k[5], sm[0]))
            try:
                c = SMBConnection("MEGAST", "127.0.0.1", sess_port=44500, timeout=60); c.login("atari", "zle-haslo")
                ok("zle haslo odrzucone", False)
            except Exception as e:
                ok("zle haslo odrzucone", "LOGON_FAILURE" in str(e), str(e)[:60])
            c = SMBConnection("MEGAST", "127.0.0.1", sess_port=44500, timeout=120)
            c.login("atari", PW); ok("logowanie", True, "dialekt %x" % c.getDialect())
            names = [f.get_longname() for f in c.listPath("ATARI", "*")]
            ok("lista C:\\USERS", "DOCUMENT" in names, " ".join(names))
            t0 = time.time(); b = io.BytesIO(); c.getFile("ATARI", "DOCUMENT\\BIG.BIN", b.write); dt = time.time() - t0
            ok("odczyt 100000 B", b.getvalue() == big, "%.1f KB/s" % (100000 / 1024 / max(dt, 0.01)))
            data = bytes((i * 7 + 3) & 255 for i in range(60000))
            t0 = time.time(); c.putFile("ATARI", "DOCUMENT\\UP.BIN", io.BytesIO(data).read); dt = time.time() - t0
            b = io.BytesIO(); c.getFile("ATARI", "DOCUMENT\\UP.BIN", b.write)
            ok("zapis 60000 B + odczyt", b.getvalue() == data, "%.1f KB/s" % (60000 / 1024 / max(dt, 0.01)))
            c.createDirectory("ATARI", "NOWY")
            c.rename("ATARI", "DOCUMENT\\UP.BIN", "NOWY\\PRZEN.BIN")
            names = [f.get_longname() for f in c.listPath("ATARI", "NOWY\\*")]
            ok("mkdir + przeniesienie", "PRZEN.BIN" in names)
            # dlugie nazwy (VFAT w jadrze, 30.12.2026)
            ldata = b"Dlugie nazwy w ATOS " * 500
            c.putFile("ATARI", "DOCUMENT\\Dlugi plik z Windows.txt", io.BytesIO(ldata).read)
            names = [f.get_longname() for f in c.listPath("ATARI", "DOCUMENT\\*")]
            ok("dluga nazwa: zapis + lista", "Dlugi plik z Windows.txt" in names, " ".join(names))
            b = io.BytesIO(); c.getFile("ATARI", "DOCUMENT\\dlugi PLIK z windows.TXT", b.write)
            ok("dluga nazwa: odczyt (inna wielkosc liter)", b.getvalue() == ldata)
            c.createDirectory("ATARI", "Katalog z dluga nazwa")
            c.rename("ATARI", "DOCUMENT\\Dlugi plik z Windows.txt", "Katalog z dluga nazwa\\Przeniesiony plik.txt")
            names = [f.get_longname() for f in c.listPath("ATARI", "Katalog z dluga nazwa\\*")]
            ok("dluga nazwa: katalog + przeniesienie", "Przeniesiony plik.txt" in names)
            c.putFile("ATARI", "Katalog z dluga nazwa\\Zostaje na dysku.txt", io.BytesIO(b"zostaje").read)
            c.deleteFile("ATARI", "Katalog z dluga nazwa\\Przeniesiony plik.txt")
            names = [f.get_longname() for f in c.listPath("ATARI", "Katalog z dluga nazwa\\*")]
            ok("dluga nazwa: kasowanie", "Przeniesiony plik.txt" not in names and "Zostaje na dysku.txt" in names)
            c.deleteFile("ATARI", "NOWY\\PRZEN.BIN"); c.deleteDirectory("ATARI", "NOWY")
            names = [f.get_longname() for f in c.listPath("ATARI", "*")]
            ok("kasowanie pliku i katalogu", "NOWY" not in names)
            c.logoff()
            sm = [int.from_bytes(atosctl.read_mem(sym, "kdbg_smbd", 32)[j:j + 4], "big") for j in range(0, 32, 4)]
            log("  SMBD: polaczen %d, logowan %d, odrzuconych %d, zadan %d, czytano %d B, zapisano %d B" % tuple(sm[1:7]))
    except Exception as e:
        log("  WYJATEK: %r" % e); res["wyjatek"] = False
    finally:
        R.finish(p, stop)
    shutil.copyfile(R.IMG, os.path.join(atosctl.WORK, "smbd-after.img"))       # fsck.fat w VM
    r = subprocess.run([sys.executable, os.path.join(HERE, "fat_fsck.py"), R.IMG], capture_output=True, text=True)
    last = [l for l in r.stdout.splitlines() if "WYNIK" in l]
    ok("fsck obrazu po tescie", r.returncode < 2, last[-1] if last else "")
    log("WYNIK: " + ("PASS" if res and all(res.values()) else "FAIL"))
    open(os.path.join(atosctl.WORK, "SMBD-TEST.TXT"), "w").write("\n".join(out) + "\n")
