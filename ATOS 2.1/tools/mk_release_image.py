#!/usr/bin/env python3
r"""Czysty obraz wydania ATOS (beta) - od zera, z bialej listy.

    mk_release_image.py --source ATOS.img --build build --out ATOS.img [--version 2.1-beta2] [--changes docs/BETA2-ZMIANY.TXT]
                        [--extra GAMES=host/dir ...] [--stage DIR]

Co robi:
  1. tworzy NOWY obraz AHDI (create_ahdi_fat16_image.py: C: 256 MB, D: 512 MB),
  2. z obrazu zrodlowego kopiuje TYLKO pozycje z SOURCE_KEEP (system ATOS,
     nasze aplikacje, konfiguracje) - nigdy gier/programow cudzych,
  3. nadpisuje je swiezymi plikami z katalogu build (FRESH),
  4. wpisuje czyste konfiguracje pulpitu (bez skrotow do usunietych rzeczy),
     nowy, PUSTY dysk swiata TOS (\SYSTEM\TOSDISK.IMG),
  5. \AUTO\ATOSBOOT.PRG + ATOSBIOS.IMG (start spod TOS/EmuTOS w ROM),
  6. sektor glowny "niewykonywalny" z rozmiarem dysku (root_nonexec.py),
  7. sprawdza wynik fat_fsck.py - obraz z bledami nie jest oddawany.

Obraz jest ten sam dla IDE (TF536) i ACSI (PAK68/3, ACSI2STM).
"""
import argparse
import os
import pathlib
import shutil
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import fat_fsck as F  # noqa: E402

# --- what may come from the source image ------------------------------------
# Directories copied whole (minus SKIP), and single files.
SOURCE_KEEP_DIRS = [
    "\\SYSTEM\\COMMAND", "\\SYSTEM\\DRV", "\\SYSTEM\\KERNEL", "\\SYSTEM\\BOOT",
    "\\SYSTEM\\LANG", "\\BIOS", "\\TOS\\HWTEST",
]
SOURCE_KEEP_SYSTEM_FILES = [
    # modules and services
    "BOOT.SYS", "CORE.SYS", "VFS.SYS", "PROC.SYS", "TIMER.SYS", "EVENT.SYS",
    "INPUT.SYS", "SHELL.SYS", "VOFA.SYS", "TOS.SYS",
    "INIT.APP", "GFX.APP", "GUI.APP", "DESKTOP.APP", "EXWAIT.APP",
    # data
    "ICONS.DAT", "WALL.DAT", "LANGUAGE.CFG", "LOOK.CFG", "MICROMOD.LIC", "WORLD.GO",
]
# Our own applications in \SYSTEM\APP (everything else there is left out:
# test programs, ports of commercial games, tracker modules of unknown licence).
SOURCE_KEEP_APPS = [
    "DESKTOP.APP", "MONODESK.APP", "COMMAND.APP", "AC.APP", "TEXTCMD.APP", "NOTE.APP",
    "SYSINFO.APP", "SYSINFO.PNG", "SETUP.APP", "HW.APP", "PATH.APP", "TASKMGR.APP",
    "PLASMA.APP", "ARKANOID.APP", "MODPLAY.APP", "SETTINGS.APP", "FILEOPS.APP",
    "UNPACK.APP", "UNRAR.APP",
]
SOURCE_KEEP_ROOT_FILES = ["BIOS.CFG"]
EMPTY_DIRS = ["\\USERS\\DOCUMENT", "\\USERS\\DOWNLOAD", "\\USERS\\DESKTOP", "\\TRASH", "\\GAMES", "\\TOS"]

# --- fresh builds that replace the source copies ------------------------------
FRESH_SYSTEM = ["KERNEL.SYS", "BOOT.SYS", "INPUT.SYS", "ACSI.SYS", "WORLD.IMG", "WORLD16.IMG", "STTOS.IMG", "STTOS16.IMG", "STMIRROR.BIN"]
FRESH_APPS = ["DESKTOP.APP", "PRIOTEST.APP", "STRESS.APP", "NETWORK.APP", "DISKS.APP", "WEB.APP", "FILEOPS.APP", "AC.APP", "UNPACK.APP", "UNRAR.APP", "SETTINGS.APP",
              "SYSINFO.APP", "TASKMGR.APP", "MODPLAY.APP", "ARABENCH.APP"]
FRESH_AUTO = ["ATOSBOOT.PRG", "ATOSBIOS.IMG"]
FRESH_DRV = ["ASND.SYS", "USB.SYS", "NET.SYS", "SMB.SYS", "SMBD.SYS",          # \SYSTEM\DRV: loaded only when the device is found
             # PCI video on the Aramis cards: R100-RV200, RV250/RV280, NV20-NV28 (+ the older RADEON.SYS)
             "RADEON7K.SYS", "RADEON9K.SYS", "GF3.SYS", "RADEON.SYS"]
FRESH_TOS = {"HWTEST": ["HWTEST.TOS"],
             # test wielu programow TOS naraz: dwie kopie w osobnych folderach
             "COUNT1": ["TOSCOUNT.TOS"], "COUNT2": ["TOSCOUNT.TOS"]}

# --- clean desktop configuration ---------------------------------------------
LAUNCH_CFG = """; ATOS desktop launcher - one entry per line: LABEL=path
; path is a full application path, or *TERMINAL / *TRASH for builtins,
; *D\\FOLDER opens a folder.  The applications of the dock (DOCK.CFG) are
; not repeated here: the desktop keeps the computer, the folders and the trash.
TRASH=*TRASH
ARKANOID=\\SYSTEM\\APP\\ARKANOID.APP
NETWORK=\\SYSTEM\\APP\\NETWORK.APP
DISKS=\\SYSTEM\\APP\\DISKS.APP
WWW=\\SYSTEM\\APP\\WEB.APP
TOS=*D\\TOS
GAMES=*D\\GAMES
"""
DESKTOP_CFG = """RES=3
THEME=2
WALL=5
TOSTA=0
TOSTT=0
MY ATARI=6,0
GAMES=6,1
TOS=6,2
ARKANOID=6,3
TERMINAL=6,4
TRASH=6,6
"""
DOCK_CFG = """COMMANDER=\\SYSTEM\\APP\\AC.APP
COMMAND=\\SYSTEM\\APP\\COMMAND.APP
NOTE=\\SYSTEM\\APP\\NOTE.APP
SYSINFO=\\SYSTEM\\APP\\SYSINFO.APP
TASKMGR=\\SYSTEM\\APP\\TASKMGR.APP
SETTINGS=\\SYSTEM\\APP\\SETTINGS.APP
MODPLAY=\\SYSTEM\\APP\\MODPLAY.APP
PLASMA=\\SYSTEM\\APP\\PLASMA.APP
"""
ICONS_CFG = """ICONS2
app:\\SYSTEM\\APP\\MODPLAY.APP=46
app:\\SYSTEM\\APP\\ARKANOID.APP=2
"""


def lf(text):
    """ATOS configuration files: plain LF.  DESKTOP.APP keeps a CR inside the
    value (RES=3<CR> is not a mode), so a CRLF DESKTOP.CFG left the desktop
    in the fallback mono mode."""
    return text.replace("\r\n", "\n").encode("latin1")


def crlf(text):
    return text.replace("\r\n", "\n").replace("\n", "\r\n").encode("latin1")


class Reader:
    """Read-only access to the first partition of an AHDI image."""

    def __init__(self, path):
        self.f = open(path, "rb")
        parts = F.partitions(self.f)
        if not parts:
            raise SystemExit("zrodlo: brak partycji")
        _, _, start, size = parts[0]
        self.v = F.Fat16(self.f, start, size, F.Report(False), False)

    def chain(self, c):
        out = []
        while 2 <= c < 0xFFF0 and c not in out:
            out.append(c)
            c = self.v.nxt(c)
        return out

    def entries(self, cl):
        v = self.v
        raw = v.rd(v.root_off, v.root_bytes) if cl == 0 else b"".join(v.rd(v.coff(c), v.cb) for c in self.chain(cl))
        for i in range(0, len(raw), 32):
            e = raw[i:i + 32]
            if len(e) < 32 or e[0] == 0:
                return
            if e[0] == 0xE5 or (e[11] & 0x0F) == 0x0F or e[11] & 0x08 or e[:2] in (b". ", b".."):
                continue
            nm = e[:8].decode("latin1").rstrip()
            ex = e[8:11].decode("latin1").rstrip()
            yield (nm + ("." + ex if ex else "")), e[11], F.le16(e, 26), F.le32(e, 28)

    def lookup(self, path):
        cl, attr, size = 0, 0x10, 0
        for part in [p for p in path.split("\\") if p]:
            for name, a, c, s in self.entries(cl):
                if name.upper() == part.upper():
                    cl, attr, size = c, a, s
                    break
            else:
                return None
        return cl, attr, size

    def read(self, cl, size):
        v = self.v
        data = b"".join(v.rd(v.coff(c), v.cb) for c in self.chain(cl))
        return data[:size]

    def export_dir(self, cl, host):
        host.mkdir(parents=True, exist_ok=True)
        n = 0
        for name, a, c, s in self.entries(cl):
            if a & 0x10:
                n += self.export_dir(c, host / name)
            else:
                (host / name).write_bytes(self.read(c, s) if c else b"")
                n += 1
        return n

    def export_file(self, path, host):
        r = self.lookup(path)
        if not r or r[1] & 0x10:
            raise SystemExit("zrodlo: brak pliku " + path)
        host.parent.mkdir(parents=True, exist_ok=True)
        host.write_bytes(self.read(r[0], r[2]) if r[0] else b"")


def run(*cmd):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True)
    if r.returncode != 0:
        raise SystemExit("blad: %s\n%s%s" % (" ".join(map(str, cmd)), r.stdout, r.stderr))
    return r.stdout.strip()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--source", required=True, type=pathlib.Path)
    ap.add_argument("--build", required=True, type=pathlib.Path, help="katalog build/ (z build/system)")
    ap.add_argument("--out", required=True, type=pathlib.Path)
    ap.add_argument("--stage", type=pathlib.Path, default=None)
    ap.add_argument("--version", default="2.1-beta3")
    ap.add_argument("--changes", type=pathlib.Path, help="lista zmian do C:\\ZMIANY.TXT")
    ap.add_argument("--extra", action="append", default=[], metavar="\\DIR=HOSTDIR",
                    help="dodatkowe drzewo do obrazu (tylko wolne oprogramowanie!)")
    ap.add_argument("--readme", type=pathlib.Path, help="plik tekstowy do C:\\CZYTAJ.TXT")
    a = ap.parse_args()

    stage = a.stage or a.out.with_suffix(".stage")
    if stage.exists():
        shutil.rmtree(stage)
    stage.mkdir(parents=True)
    bs = a.build / "system"
    src = Reader(a.source)

    # 1. staging tree
    S = stage / "C"
    sysd = S / "SYSTEM"
    for d in SOURCE_KEEP_DIRS:
        r = src.lookup(d)
        if r and r[1] & 0x10:
            src.export_dir(r[0], S / d.strip("\\").replace("\\", "/"))
    for f in SOURCE_KEEP_SYSTEM_FILES:
        src.export_file("\\SYSTEM\\" + f, sysd / f)
    for f in SOURCE_KEEP_APPS:
        src.export_file("\\SYSTEM\\APP\\" + f, sysd / "APP" / f)
    for f in SOURCE_KEEP_ROOT_FILES:
        src.export_file("\\" + f, S / f)
    # fresh builds
    for f in FRESH_SYSTEM:
        shutil.copy(bs / f, sysd / f)
    # The frozen 68000 kernel (last 68000 release, 2026-12-04): the BIOS boots
    # it on a 68000/010, where KERNEL.SYS (68020+) refuses to start.
    # A/B: a fresh image starts with the release kernel as its fallback; the
    # kernel replaces KERNEL.BAK itself after 30 s on the desktop.
    shutil.copy(bs / "KERNEL.SYS", sysd / "KERNEL.BAK")
    k0 = HERE.parent.parent / "ATOS_68000_OSTATNIA_2026-12-04" / "binaria" / "KERNEL0.SYS"
    if k0.exists():
        shutil.copy(k0, sysd / "KERNEL0.SYS")
    else:
        print("UWAGA: brak", k0, "- obraz nie uruchomi sie na 68000")
    for f in FRESH_APPS:
        shutil.copy(bs / f, sysd / "APP" / f)
    (sysd / "DRV").mkdir(exist_ok=True)
    for f in FRESH_DRV:
        shutil.copy(bs / f, sysd / "DRV" / f)
    # WebATOS: root certificates for HTTPS (Makefile: tools/mk_web_cacerts.py)
    if (bs / "CACERTS.BIN").exists():
        (sysd / "WEB").mkdir(exist_ok=True)
        shutil.copy(bs / "CACERTS.BIN", sysd / "WEB" / "CACERTS.BIN")
    (S / "AUTO").mkdir(exist_ok=True)
    for f in FRESH_AUTO:
        shutil.copy(bs / f, S / "AUTO" / f)
    for d, files in FRESH_TOS.items():
        (S / "TOS" / d).mkdir(parents=True, exist_ok=True)
        for f in files:
            shutil.copy(bs / f, S / "TOS" / d / f)
        if d.startswith("COUNT"):
            (S / "TOS" / d / "TOS.CFG").write_bytes(b"WRITE=1\r\n")
    # clean configuration
    menu = HERE.parent / "config" / "system" / "MENU.CFG"
    shutil.copy(menu, sysd / "MENU.CFG")
    # .TXT opens in the ATARI COMMANDER viewer (FILE > INSTALL APPLICATION changes it)
    shutil.copy(HERE.parent / "config" / "system" / "ASSOC.CFG", sysd / "ASSOC.CFG")
    (sysd / "LAUNCH.CFG").write_bytes(lf(LAUNCH_CFG))
    (sysd / "DESKTOP.CFG").write_bytes(lf(DESKTOP_CFG))
    (sysd / "DOCK.CFG").write_bytes(lf(DOCK_CFG))
    (sysd / "ICONS.CFG").write_bytes(lf(ICONS_CFG))
    (sysd / "VERSION.TXT").write_bytes(lf("ATOS %s\n" % a.version))
    # TOS world disk: empty except the launcher agent.  Without ATOSRUN.PRG
    # (EMUDESK.INF #Z) the world boots into EmuDesk and a double-clicked
    # TOS program showed the EmuDesk window instead of running.
    shutil.copy(bs / "ATOSRUN.PRG", stage / "ATOSRUN.PRG")
    run(sys.executable, HERE / "mk_tos_disk.py", stage / "TOSDISK.IMG", stage / "ATOSRUN.PRG",
        "--autorun", "ATOSRUN.PRG")
    shutil.copy(stage / "TOSDISK.IMG", sysd / "TOSDISK.IMG")
    if a.readme:
        (S / "CZYTAJ.TXT").write_bytes(crlf(a.readme.read_text()))
    zm = a.changes or (HERE.parent / "docs" / "BETA2-ZMIANY.TXT")
    if zm.exists():
        (S / "ZMIANY.TXT").write_bytes(crlf(zm.read_text()))
    # Third-party code inside the system and its licences (GPL: EmuTOS in
    # WORLD/STTOS, dmc_unrar in UNRAR.APP; micromod in MODPLAY; the 8x16 font).
    root = HERE.parent
    (S / "LICENSES").mkdir(exist_ok=True)
    for src_rel, name in (("licenses/emutos-GPL-2.0.txt", "GPL2.TXT"),
                          ("licenses/emutos-NOTICE", "EMUTOS.TXT"),
                          ("licenses/atarist-font-LICENSE", "FONT.TXT"),
                          ("system/unpack/DMC_UNRAR_COPYING.txt", "UNRAR.TXT"),
                          ("third_party/micromod/LICENSE.txt", "MICROMOD.TXT"),
                          ("work/upgame/FASTER/README.TXT", "FASTER.TXT")):
        if (root / src_rel).exists():
            shutil.copy(root / src_rel, S / "LICENSES" / name)
    # empty folders: install_tree.py creates every directory it walks
    for d in EMPTY_DIRS:
        (S / d.strip("\\").replace("\\", "/")).mkdir(parents=True, exist_ok=True)
    extras = []
    for spec in a.extra:
        d, _, host = spec.partition("=")
        extras.append((d, pathlib.Path(host)))

    # 2. new image
    if a.out.exists():
        a.out.unlink()
    print(run(sys.executable, HERE / "create_ahdi_fat16_image.py", a.out))
    # KERNEL.SYS first, through the tool that knows the boot layout
    print(run(sys.executable, HERE / "install_boot_sys.py", a.out, sysd / "KERNEL.SYS"))
    order = ["SYSTEM", "AUTO", "BIOS", "TOS", "LICENSES"]
    for top in order + sorted(p.name for p in S.iterdir() if p.is_dir() and p.name not in order):
        if (S / top).is_dir():
            print(top, run(sys.executable, HERE / "install_tree.py", a.out, "\\" + top, S / top))
    rootfiles = [p for p in S.iterdir() if p.is_file()]
    if rootfiles:
        tmp = stage / "rootfiles"
        tmp.mkdir()
        for p in rootfiles:
            shutil.copy(p, tmp / p.name)
        print("root", run(sys.executable, HERE / "install_tree.py", a.out, "\\", tmp))
    for d, host in extras:
        print(d, run(sys.executable, HERE / "install_tree.py", a.out, d, host))
    print(run(sys.executable, HERE / "root_nonexec.py", a.out))

    # 3. verify
    r = subprocess.run([sys.executable, str(HERE / "fat_fsck.py"), str(a.out)], capture_output=True, text=True)
    print(r.stdout)
    if r.returncode >= 2:
        raise SystemExit("fsck: obraz ma bledy - nie oddaje")
    print("GOTOWE:", a.out)


if __name__ == "__main__":
    main()
