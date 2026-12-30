#!/usr/bin/env python3
"""Long file names (VFAT) in system/kernel_fat.c, on the host.  Builds FAT16
and FAT32 images with long names (pyfatfs, as Windows would), runs the ATOS
operations (tests/test_fat_lfn_host.c: read by long name / alias / nested,
create, mkdir, replace, 12 aliases of one prefix, move, rename both ways,
delete, a full directory that grows) and reads the result back with pyfatfs;
fsck.fat too when it is installed.  Skipped without pyfatfs."""
import os, shutil, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
def main():
    try:
        from pyfatfs.PyFat import PyFat
        from pyfatfs.PyFatFS import PyFatFS
    except Exception:
        print("SKIP: no pyfatfs (pip install pyfatfs)"); return 0
    tmp = tempfile.mkdtemp(prefix="lfn-"); exe = os.path.join(tmp, "lfn")
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I" + os.path.join(ROOT, "include"), "-o", exe,
                    os.path.join(HERE, "test_fat_lfn_host.c"), os.path.join(ROOT, "system", "kernel_fat.c")], check=True)
    bad = 0
    for ft, mb in ((16, 64), (32, 40)):
        img = os.path.join(tmp, "fat%d.img" % ft)
        open(img, "wb").truncate(mb * 1024 * 1024)
        pf = PyFat(); pf.mkfs(img, fat_type=ft); pf.close()
        fs = PyFatFS(img, encoding="ibm437")
        fs.writebytes("/Long Document Name.txt", b"from windows " * 100)
        fs.makedir("/My Folder"); fs.writebytes("/My Folder/Inner File.dat", bytes(range(256)) * 20)
        fs.writebytes("/SHORT.TXT", b"short"); fs.writebytes("/caf\u00e9 menu.txt", b"accent")
        fs.close()
        r = subprocess.run([exe, img], capture_output=True, text=True, errors="replace")
        print("== FAT%d" % ft); print(r.stdout)
        if r.returncode: bad += 1; continue
        fs = PyFatFS(img)
        names = set(fs.listdir("/")); sub = set(fs.listdir("/New Long Directory"))
        exp = {"New Long Directory", "Now a long name.txt", "ReadMe.Txt", "Very long name number 12.txt", "caf\u00e9 menu.txt"}
        ok = exp <= names and "Long Document Name.txt" not in names and "My Folder" not in names and \
             sub == {"Renamed long file.txt", "Second file with name.bin"} and \
             fs.readbytes("/New Long Directory/Renamed long file.txt") == b"replaced by ATOS" and \
             len(fs.readbytes("/New Long Directory/Second file with name.bin")) == 100000
        fs.close()
        print("pyfatfs read-back:", "OK" if ok else "FAIL")
        if not ok: bad += 1
        if shutil.which("fsck.fat"):
            f = subprocess.run(["fsck.fat", "-n", img], capture_output=True, text=True)
            print("fsck.fat:", f.returncode, f.stdout.strip().splitlines()[-1])
            if f.returncode: bad += 1
    shutil.rmtree(tmp, ignore_errors=True)
    print("FAIL" if bad else "PASS")
    return 1 if bad else 0
if __name__ == "__main__":
    sys.exit(main())
