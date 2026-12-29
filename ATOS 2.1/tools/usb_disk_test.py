#!/usr/bin/env python3
"""Pendrive na NetUSBee (29.12.2026).  Hatari Aramis z --netusbee on i
--usb-disk <obraz MBR+FAT32 z tools/fat32_test.py>: USB.SYS rozpoznaje pamiec
masowa (Bulk-Only + SCSI), jadro dopisuje jej partycje jako kolejna litere,
test jadra (kdbg_test_spawn 15) czyta i zapisuje pliki na pendrivie, a po
wyjsciu obraz jest sprawdzany wlasnym czytnikiem FAT32.
Wynik: work/USB-DISK-TEST.TXT"""
import os, shutil, sys, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import fat32_test as F
import atos_dev, atosctl, release_test as R
out = F.out
def word(sym, n, k=0):
    return int.from_bytes(atosctl.read_mem(sym, n, 4 * (k + 1))[4 * k:4 * k + 4], "big")

if __name__ == "__main__":
    sym = atosctl.load_symbols(); ok = False
    F.make()
    shutil.copyfile(os.path.join(atos_dev.ROOT, "work", "ATOS-TEST.img"), R.IMG)
    a = R.aramis_args(R.BIOS); i = a.index("--ide-master")
    a[i + 2:i + 2] = ["--netusbee", "on", "--usb-disk", F.FIMG]
    F.log("== 060 + Radeon 9000 + NetUSBee z pendrive'em (obraz MBR + FAT32, 64 MB)")
    p, stop = R.start(a)
    try:
        if atos_dev.wait_desktop(sym, timeout=240):
            for _ in range(20):
                b = atosctl.read_mem(sym, "kdbg_usb_msd", 24)
                u = [int.from_bytes(b[k:k + 4], "big") for k in range(0, 24, 4)]
                if u[0]: break
                time.sleep(2)
            F.log("  USB: podlaczenia %d, sektorow %d, nowych woluminow %d, bledy odczytu %d zapisu %d" % (u[0], u[1], u[2], u[4], u[5]))
            atosctl.send(["hatari-debug w $%x 0 0 0 15" % sym["kdbg_test_spawn"]]); time.sleep(40)
            b = atosctl.read_mem(sym, "kdbg_fat32", 64)
            k = [int.from_bytes(b[j:j + 4], "big") for j in range(0, 64, 4)]
            idv = k[1]; ids = bytes([(idv >> 16) & 255, (idv >> 8) & 255, idv & 255]).decode(errors="replace")
            F.log("  jadro: etap %d, woluminow %d, litera %s, id %s, wolne klastry %d" % (
                k[0], k[13], chr(k[14]) if k[14] else "-", ids, k[2]))
            exp_new = F.fsum(bytes((j ^ (j >> 8) ^ 0x5a) & 0xff for j in range(40000)))
            F.log("  odczyt: README %s, BIG.BIN %s; zapis NEW.TXT %d, odczyt %s, mkdir %d, A.TXT %d, delete %d" % (
                "OK" if k[3] == F.fsum(F.README) else "BLAD", "OK" if k[5] == F.fsum(F.BIG) else "BLAD",
                k[7] - (1 << 32) if k[7] >> 31 else k[7], "OK" if k[8] == exp_new else "BLAD", k[9], k[10], k[11]))
            b = atosctl.read_mem(sym, "kdbg_usb_msd", 24)
            u = [int.from_bytes(b[j:j + 4], "big") for j in range(0, 24, 4)]
            F.log("  USB po tescie: bledy odczytu %d, zapisu %d" % (u[4], u[5]))
            try: atosctl.shot("usb_pendrive")
            except BaseException: pass
            ok = (u[0] >= 1 and u[2] >= 1 and k[0] == 7 and ids == "F32" and k[3] == F.fsum(F.README)
                  and k[5] == F.fsum(F.BIG) and k[7] == 0 and k[8] == exp_new and k[9] == 0 and k[10] == 0
                  and k[11] == 0 and u[4] == 0 and u[5] == 0)
    finally:
        R.finish(p, stop)
    F.log("  obraz pendrive'a po tescie:"); ok = F.verify() and ok
    try: shutil.copyfile(F.FIMG, os.path.join(atos_dev.ROOT, "work", "usb-after.img"))
    except Exception: pass
    F.log("WYNIK: " + ("PASS" if ok else "FAIL"))
    open(os.path.join(atosctl.WORK, "USB-DISK-TEST.TXT"), "w").write("\n".join(out) + "\n")
