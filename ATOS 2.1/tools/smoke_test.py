#!/usr/bin/env python3
r"""Test dymny wydania ATOS w Hatari - jedno polecenie, trzy konfiguracje.

    python3 tools/smoke_test.py <katalog-wydania> [--hatari DIR] [--only NAZWA]

Katalog wydania: ATOS21_*_IDE_ACSI.img, BIOS_ROM_E00000.bin, ROM_EMUTOS_256K_UK.img.
Konfiguracje:
  tf536        Mega ST + TF536 64 MB TT-RAM, dysk IDE,  BIOS ATOS w ROM
  pak3         Mega ST + PAK68/3 16 MB TT-RAM, dysk ACSI, BIOS ATOS w ROM
  pak3-emutos  jak pak3, ale w ROM EmuTOS: start przez \AUTO\ATOSBOOT.PRG
  st-only      Mega ST + PAK68/3 bez FRAK (68030, 4 MB ST-RAM), pulpit mono
  st-68000     goly Mega ST: 68000 8 MHz, 4 MB, bez karty i TT-RAM, BIOS ST
               (regresja: PANIC "illegal instruction" od MOVEC przy starcie)
Kroki w kazdej: pulpit (w tle HWTEST.TOS w oknie swiata TOS przez
\\SYSTEM\\WORLD.RUN na kopii obrazu) -> folder GAMES -> FASTER (tryb ST) -> ESC ESC, Y
(powrot bez resetu) -> DESK > SHUT DOWN (CPU zatrzymany).  Wynik: PASS/FAIL
na krok, zrzuty w <katalog>/logs/smoke-<konfiguracja>-*.png, podsumowanie
w logs/SMOKE.TXT.  Obraz testowany jest na KOPII (APFS clone), oryginal
zostaje nietkniety.
"""
import argparse, glob, json, os, re, shutil, subprocess, sys, time

ap = argparse.ArgumentParser()
ap.add_argument("release")
ap.add_argument("--hatari", default=os.path.join(os.path.dirname(__file__), "..", "..", "ATOS_AKTUALNY"))
ap.add_argument("--only")
a = ap.parse_args()
R = os.path.abspath(a.release); H = os.path.abspath(a.hatari)
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
IMG = sorted(glob.glob(os.path.join(R, "ATOS*_IDE_ACSI.img")))[0]
LOG = os.path.join(R, "logs"); os.makedirs(LOG, exist_ok=True)
sym = {}
for l in subprocess.run(["m68k-elf-nm", os.environ.get("SMOKE_ELF") or os.path.join(ROOT, "build/system/kernel.elf")], capture_output=True, text=True).stdout.splitlines():
    p = l.split()
    if len(p) == 3: sym[p[2]] = int(p[0], 16)

CONFIGS = {
    "tf536": dict(ttram=64, disk="ide", rom="BIOS_ROM_E00000.bin", boot=40),
    "pak3": dict(ttram=16, disk="acsi", rom="BIOS_ROM_E00000.bin", boot=40),
    "pak3-emutos": dict(ttram=16, disk="acsi", rom="ROM_EMUTOS_256K_UK.img", boot=70),
    # Mega ST + PAK68/3 without FRAK: 4 MB ST-RAM only.  No TOS world, no ST
    # mode, the desktop stays in mono (8 bpp needs TT-RAM for its buffers).
    "st-only": dict(ttram=0, disk="acsi", rom="BIOS_ROM_E00000.bin", boot=45, st_only=True),
    # Plain Mega ST: 68000 at 8 MHz, no accelerator, no TT-RAM, no PMMU.  Any
    # 68020+ instruction on the boot path (MOVEC/PMOVE) ends in a kernel PANIC
    # here (ksnd_boot -> card030_probe_id, fixed in 077a4b5).  ROM: the ST BIOS
    # (BIOS_ROM_ST.bin in the release, else build/bios_st.bin).  Steps: boot to
    # the desktop with the kernel in ST-RAM; SHUT DOWN is skipped (640x400 mono
    # layout differs from the coordinates used for the card).
    "st-68000": dict(ttram=0, disk="acsi", rom="BIOS_ROM_ST.bin",
                     rom_fallback=os.path.join(ROOT, "build/bios_st.bin"),
                     boot=90, st_only=True, cpu68000=True),
}

def rom_path(cf):
    p = os.path.join(R, cf["rom"])
    if not os.path.exists(p) and cf.get("rom_fallback") and os.path.exists(cf["rom_fallback"]):
        p = cf["rom_fallback"]
    return p

def run_config(name, cf):
    img = "/tmp/smoke-%s.img" % name
    if os.path.exists(img): os.unlink(img)
    subprocess.run(["cp", "-c", IMG, img], check=True)          # APFS clone
    # \SYSTEM\WORLD.RUN: the kernel "double-clicks" \TOS\HWTEST\HWTEST.TOS
    # as soon as the TOS world's launcher agent listens (world_test_autorun).
    wr = "/tmp/smoke-worldrun"; os.makedirs(wr, exist_ok=True)
    with open(os.path.join(wr, "WORLD.RUN"), "wb") as f: f.write(b"\\TOS\\HWTEST\\HWTEST.TOS\r\n")
    subprocess.run([sys.executable, os.path.join(ROOT, "tools/install_tree.py"), img, "\\SYSTEM", wr],
                   check=True, stdout=subprocess.DEVNULL)
    fifo = "/tmp/smoke.fifo"; out = "/tmp/smoke-%s.out" % name
    if os.path.exists(fifo): os.unlink(fifo)
    if cf.get("cpu68000"):
        hw = ["--machine", "megast", "--cpulevel", "0", "--cpuclock", "8", "--memsize", "4",
              "--ttram", "0", "--tf536", "off", "--monitor", "mono"]
    else:
        hw = ["--machine", "megast", "--cpulevel", "3", "--cpuclock", "32",
              "--memsize", "4", "--ttram", str(cf["ttram"]), "--tf536", "off" if cf.get("st_only") else "on", "--graphics-card", "vofa",
              "--gfx-chip", "et4000", "--monitor", "rgb", "--mmu", "on", "--cpu-exact", "off"]
    args = ["-c", H + "/hatari.cfg"] + hw + [
            "--compatible", "off", "--fast-forward", "off", "--tos", rom_path(cf),
            "--patch-tos", "false", "--statusbar", "false", "--borders", "false", "--sound", "off",
            "--natfeats", "on", "--confirm-quit", "false", "--cmd-fifo", fifo]
    if cf["disk"] == "ide":
        args += ["--ide-master", img] + sum([["--acsi", "%d=none" % i] for i in range(8)], [])
    else:
        args += ["--ide-master", "none", "--acsi", "0=" + img] + sum([["--acsi", "%d=none" % i] for i in range(1, 8)], [])
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    lo = open(out, "w")
    proc = subprocess.Popen([H + "/hatari"] + args, stdout=lo, stderr=subprocess.STDOUT, env=env)
    for _ in range(200):
        if os.path.exists(fifo): break
        time.sleep(0.05)
    w = open(fifo, "w")
    def c(s, d=0.15): w.write(s + "\n"); w.flush(); time.sleep(d)
    seq = [0]
    def ev(x, y, b):
        seq[0] = (seq[0] + 1) & 0xff
        v = (x << 20) | (y << 10) | (b << 8) | seq[0]
        c("hatari-debug w $%x %s" % (sym["kdbg_test_mouse"], " ".join("$%02x" % q for q in v.to_bytes(4, "big"))), 0.09)
    def clk(x, y): ev(x, y, 0); time.sleep(0.3); ev(x, y, 1); ev(x, y, 0)
    def dbl(x, y): ev(x, y, 0); time.sleep(0.3); ev(x, y, 1); ev(x, y, 0); ev(x, y, 1); ev(x, y, 0)
    def shot(tag): c("hatari-debug screenshot %s/smoke-%s-%s.png" % (LOG, name, tag), 0.8)
    marks = [0]
    def mem(symname, n=4):
        marks[0] += 1; tag = "MEMQ%d" % marks[0]
        c("hatari-debug echo %s" % tag, 0.1); c("hatari-debug m $%x %d" % (sym[symname], n), 0.6)
        lo.flush(); time.sleep(0.3)
        txt = open(out, errors="replace").read()
        m = re.search(tag + r".*?\n.*?%08X:\s+((?:[0-9A-Fa-f]{2} ?){4})" % sym[symname], txt, re.S)
        return int(m.group(1).replace(" ", ""), 16) if m else None
    def mem_at(addr):
        marks[0] += 1; tag = "MEMA%d" % marks[0]
        c("hatari-debug echo %s" % tag, 0.1); c("hatari-debug m $%x 4" % addr, 0.6)
        lo.flush(); time.sleep(0.3)
        txt = open(out, errors="replace").read()
        m = re.search(tag + r".*?\n.*?%08X:\s+((?:[0-9A-Fa-f]{2} ?){4})" % addr, txt, re.S)
        return int(m.group(1).replace(" ", ""), 16) if m else None
    def regs():
        marks[0] += 1; tag = "REGQ%d" % marks[0]
        c("hatari-debug echo %s" % tag, 0.1); c("hatari-debug r", 0.6); lo.flush(); time.sleep(0.3)
        txt = open(out, errors="replace").read(); txt = txt[txt.rfind(tag):]
        sr = re.search(r"SR=([0-9A-F]{4})", txt); nx = re.search(r"Next PC: ([0-9a-f]{8})", txt)
        stp = re.search(r"STP=(\d)", txt)
        return (sr.group(1) if sr else "?", nx.group(1) if nx else "?", stp.group(1) if stp else "?")
    res = []
    def check(step, ok, info=""):
        res.append((step, ok, info)); print("  %-28s %s %s" % (step, "PASS" if ok else "FAIL", info)); sys.stdout.flush()
    time.sleep(cf["boot"])
    shot("1-pulpit")
    pid = mem("kernel_desktop_pid")
    check("start do pulpitu", bool(pid), "desktop pid=%s" % pid)
    modes = re.findall(r"VOFA-MODE: w=(\d+) h=(\d+) stride=\d+ bpp=(\d+)", open(out, errors="replace").read())
    last = modes[-1] if modes else ("?", "?", "?")
    if cf.get("cpu68000"):
        sr, pc, _ = regs()
        check("68000: bez PANIC", bool(pid) and pc != "?", "PC=%s SR=%s" % (pc, sr))
        ktt = mem("kernel_text_delta") if "kernel_text_delta" in sym else None
        check("jadro w ST-RAM", ktt == 0, "kernel_text_delta=%s" % ktt)
    elif cf.get("st_only"):
        check("pulpit mono (brak TT-RAM)", last[2] == "1", "karta %sx%s %s bpp" % last)
        ktt = mem("kernel_text_delta") if "kernel_text_delta" in sym else None
        check("jadro w ST-RAM", ktt == 0, "kernel_text_delta=%s" % ktt)
    else:
        check("pulpit w kolorze (DESKTOP.CFG RES)", last[2] == "8", "karta %sx%s %s bpp" % last)
        ktt = mem("kernel_text_delta") if "kernel_text_delta" in sym else None
        check("jadro w TT-RAM", bool(ktt), "kernel_text_delta=%s" % ("%x" % ktt if ktt else ktt))
        # TOS program in the window: HWTEST ran to the end ('HWOK'), the agent
        # reported it (done == seq) and the window closed again by itself.
        host = 0x01BE0000 if cf["ttram"] == 16 else 0x03F00000
        wseq, wdone, hw = mem_at(host + 0x604), mem_at(host + 0x608), mem_at(host + 0x700)
        ended = mem("g_world_window_ended") if "g_world_window_ended" in sym else None
        check("TOS w oknie: HWTEST", wseq == 1 and wdone == 1 and hw == 0x48574F4B and ended == 1,
              "seq=%s done=%s r0=%s okno zamkniete=%s" % (wseq, wdone, "%x" % hw if hw is not None else "?", ended))
        dbl(650, 118); time.sleep(3); shot("2-games")         # desktop icon GAMES (column 6, row 1)
        dbl(300, 145); time.sleep(2); shot("3-faster-dir")    # FASTER folder
        dbl(300, 163); time.sleep(22); shot("4-faster-gra")   # LEMANS.PRG -> exclusive ST mode
        sr, pc, _ = regs()
        # In exclusive ST mode the CPU runs the game/RAM-TOS, not the ATOS kernel image.
        kend = sym.get("_end", 0x00100000)
        # With the kernel relocated to TT-RAM the ST range 0x80000.._end belongs
        # to the game in this mode (LEMANS runs there): count it only when the
        # kernel really runs from ST-RAM.
        inkernel = pc != "?" and ((not ktt and 0x00080000 <= int(pc, 16) < kend) or
                                  (bool(ktt) and 0x01040000 <= int(pc, 16) < 0x010C0000))   # kernel code in TT-RAM
        snap = ""
        if "kdbg_excl_snap" in sym:   # resume snapshot diagnostics: params+0x60 (TT-RAM)
            params = (0x01BE0000 if cf["ttram"] == 16 else 0x03F00000) + 0x8000
            vals = [mem_at(params + 0x60 + 4 * k) for k in range(4)]
            snap = " snap=%s" % ",".join("%x" % v if v is not None else "?" for v in vals)
        check("FASTER w trybie ST", pc != "?" and not inkernel, "PC=%s%s" % (pc, snap))
        # two ESC within the 35-frame window (0.7 s); the FIFO adds a frame or two each
        if os.environ.get("SMOKE_ESC_FAST"):
            # stress: make and break of each ESC back to back (late keyboard interrupt case)
            c("hatari-event keydown 01", 0); c("hatari-event keyup 01", 0); time.sleep(0.12)
            c("hatari-event keydown 01", 0); c("hatari-event keyup 01", 0)
        else:
            c("hatari-event keypress 01", 0.05); time.sleep(0.12); c("hatari-event keypress 01", 0.05)
        time.sleep(2); shot("5-exit-dialog")
        c("hatari-event keypress 21", 0.3); time.sleep(8); shot("6-powrot")
        pid2 = mem("kernel_desktop_pid")
        check("ESC ESC, Y: powrot bez resetu", bool(pid2) and pid2 == pid, "pid przed=%s po=%s" % (pid, pid2))
    if not cf.get("cpu68000"):
        clk(16, 8); time.sleep(1.5); clk(40, 135); time.sleep(3); shot("7-shutdown-dialog")
        clk(432, 292); time.sleep(4); shot("8-shutdown")
        sr, pc, stp = regs()
        check("DESK > SHUT DOWN", sr.startswith("27") and stp == "1", "SR=%s STP=%s PC=%s" % (sr, stp, pc))
    # Quit, not SIGKILL: Hatari writes the ACSI image through stdio buffers,
    # and a kill lost the last sectors (the clean bit of FAT copy 2 after the
    # SHUT DOWN commit looked like a disk error).
    c("hatari-shortcut quit", 0.5)
    try: proc.wait(timeout=15)
    except subprocess.TimeoutExpired: proc.kill(); proc.wait()
    lo.close()
    shutil.copy(out, os.path.join(LOG, "smoke-%s.out" % name))
    fs = subprocess.run([sys.executable, os.path.join(ROOT, "tools/fat_fsck.py"), img, "--part", "1"], capture_output=True, text=True)
    fsl = fs.stdout.strip().splitlines()
    notes = [l.strip() for l in fsl if l.strip().startswith(("UWAGA", "BLAD"))][:2]
    check("dysk po tescie (fsck)", fs.returncode < 2, fsl[-1] + ("  [" + " | ".join(notes) + "]" if notes and fs.returncode else ""))
    os.unlink(img)
    return res

summary = []
for name, cf in CONFIGS.items():
    if a.only and name != a.only: continue
    print("==", name); sys.stdout.flush()
    r = run_config(name, cf)
    summary.append((name, r))
lines = ["TEST DYMNY %s  (%s)" % (os.path.basename(IMG), time.strftime("%Y-%m-%d %H:%M"))]
allok = True
for name, r in summary:
    lines.append("[%s]" % name)
    for step, ok, info in r:
        lines.append("  %-30s %s  %s" % (step, "PASS" if ok else "FAIL", info)); allok &= ok
lines.append("WYNIK: " + ("PASS" if allok else "FAIL"))
open(os.path.join(LOG, "SMOKE.TXT"), "w").write("\n".join(lines) + "\n")
print("\n".join(lines))
sys.exit(0 if allok else 1)
