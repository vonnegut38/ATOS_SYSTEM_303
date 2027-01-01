#!/usr/bin/env python3
"""Release image check + screenshots in three machines (macOS host).

  A  Mega ST + TF536 (68030, 64 MB ALT-RAM, IDE) + VOFA ET4000   ATOS BIOS
  B  Mega ST + Aramis 060 (68060, 64 MB) + PCI Radeon 9000        ATOS BIOS
  C  Mega ST + Aramis 060 + PCI Radeon 9000, EmuTOS with PCI in ROM:
     EmuTOS runs C:\\AUTO\\ATOSBOOT.PRG, which loads the ATOS BIOS and resets.

The image under test is a COPY of the release image (it is never written).
Screenshots: ../work/atos-shots/release_*.png, report: work/RELEASE-TEST.TXT.
    python3 tools/release_test.py /path/to/ATOS21_beta3_IDE_ACSI.img
"""
import os, shutil, subprocess, sys, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import atos_dev, atosctl

ROOT = atos_dev.ROOT
ARAMIS = os.path.abspath(os.path.join(ROOT, "..", "aramis_v5", "hatari"))
ARAMIS_BIN = os.path.join(ARAMIS, "hatari-src-aramis", "build", "src", "hatari")
EMUTOS_PCI = os.path.join(ARAMIS, "EMUTOS-ARAMIS-PCI.img")
# zwykly EmuTOS 256 KB w ROM (jak w Mega ST z TF536 u testerow)
EMUTOS_ST = os.path.abspath(os.path.join(ROOT, "..", "OBRAZY_ATOS_2.1-beta2", "ROM_EMUTOS_256K_UK.img"))
BIOS = os.path.join(ROOT, "build", "bios_mste.bin")
IMG = "/tmp/atos-release-test.img"
report = []

def log(s):
    print(s, flush=True); report.append(s)

def tf536_args(tos):
    """Mega ST + TF536 (68030, 64 MB ALT-RAM, IDE) + VOFA ET4000 - jak atos_dev.start_hatari"""
    b = atos_dev.BASE
    return [os.path.join(b, "hatari"), "-c", os.path.join(b, "hatari.cfg"), "--cmd-fifo", atos_dev.FIFO,
            "--machine", "megast", "--cpulevel", "3", "--cpuclock", "32", "--memsize", "4",
            "--tf536", "on", "--ttram", "64", "--graphics-card", "vofa", "--gfx-chip", "et4000",
            "--monitor", "rgb", "--mmu", "on", "--cpu-exact", "off", "--compatible", "off",
            "--fast-forward", "off", "--patch-tos", "false", "--statusbar", "false", "--borders", "false",
            "--zoom", "1", "--sound", "off", "--natfeats", "on", "--confirm-quit", "false",
            "--tos", tos, "--ide-master", IMG, "--acsi", "0=none"]

def aramis_args(tos, cards="r9k"):
    return [ARAMIS_BIN, "--machine", "megast", "--cpulevel", "6", "--fpu", "internal", "--cpuclock", "32",
            "--memsize", "4", "--ttram", "64", "--monitor", "rgb", "--mmu", "off", "--tf536", "on",
            "--graphics-card", "none", "--aramis-pci", "on", "--aramis-pci-card", cards,
            "--max-width", "2048", "--max-height", "1600", "--acsi", "0=none", "--natfeats", "on",
            "--statusbar", "false", "--borders", "false", "--zoom", "1", "--confirm-quit", "false",
            "--sound", "off", "--tos", tos, "--patch-tos", "false", "--ide-master", IMG,
            "--cmd-fifo", atos_dev.FIFO]

def start(args):
    if os.path.exists(atos_dev.FIFO):
        os.unlink(atos_dev.FIFO)
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    p = subprocess.Popen(args, stdout=open(atos_dev.LOG, "w"), stderr=subprocess.STDOUT, env=env, cwd=ROOT)
    for _ in range(200):
        if os.path.exists(atos_dev.FIFO):
            break
        time.sleep(0.05)
    stop = threading.Event()
    threading.Thread(target=atos_dev.bridge, args=(stop,), daemon=True).start()
    return p, stop

def finish(p, stop):
    try:
        atosctl.send(["hatari-shortcut quit"], timeout=20)
    except SystemExit:
        pass
    stop.set(); time.sleep(2)
    if p.poll() is None:
        p.terminate()
    p.wait()

def shot(name):
    atosctl.send(atosctl.shot("release_" + name)[0] + ["sleep 0.5"])

def act(sym, line, wait=3.0):
    try:
        atosctl.send(atosctl.action_lines(sym, line.split()) + ["sleep %.1f" % wait], timeout=90)
        return True
    except SystemExit as e:
        log("  (pominieto '%s': %s)" % (line, e)); return False

def labels(sym):
    try:
        u = atosctl.ui(sym)
    except SystemExit:
        return [], []
    return u["items"], u["windows"]

DOCK = [(270, "commander"), (311, "terminal"), (351, "note"), (390, "sysinfo"),
        (430, "mixer"), (470, "settings"), (511, "modplay"), (551, "obrazy")]

def close_top(sym):
    items, wins = labels(sym)
    vis = [w for w in wins if (w["flags"] & 1) and not (w["flags"] & 8)]
    if vis:
        w = vis[-1]
        atosctl.send(atosctl.click(sym, w["x"] + w["w"] - 10, w["y"] + 8) + ["sleep 1.5"])
        return w["title"]
    return None

def tour(sym, tag):
    """Same walk on every machine: desktop, windows, every dock program, a game."""
    shot(tag + "_01_pulpit")
    act(sym, "dbl MY ATARI"); shot(tag + "_02_my_atari")
    act(sym, "dbl TOS", 4); shot(tag + "_03_okna")
    for _ in range(4):
        if not close_top(sym):
            break
    n = 4
    for x, name in DOCK:
        atosctl.send(atosctl.click(sym, x, 573) + ["sleep 6"])
        items, wins = labels(sym)
        top = [w["title"] for w in wins if (w["flags"] & 1) and not (w["flags"] & 8)]
        log("  dock %s: okna %s" % (name, ", ".join(top)))
        shot("%s_%02d_%s" % (tag, n, name)); n += 1
        for _ in range(3):
            if not close_top(sym):
                break
    if act(sym, "dbl ARKANOID", 8):
        shot("%s_%02d_arkanoid" % (tag, n)); n += 1
        atosctl.send(["hatari-event keypress 1", "sleep 2"])
    for _ in range(3):
        if not close_top(sym):
            break
    if act(sym, "dbl WWW", 10):
        shot("%s_%02d_www" % (tag, n)); n += 1
    shot("%s_%02d_koniec" % (tag, n))

def machine(tag, title, args, boot_wait, early=None):
    log("== %s: %s" % (tag, title))
    shutil.copyfile(SRC, IMG)
    sym = atosctl.load_symbols()
    p, stop = start(args)
    try:
        if early:
            time.sleep(early[0]); shot(tag + "_0_" + early[1])
        up = atos_dev.wait_desktop(sym, timeout=boot_wait)
        log("  pulpit: %s" % ("TAK" if up else "NIE"))
        if up:
            cpu = int.from_bytes(atosctl.read_mem(sym, "kernel_cpu_type", 1), "big")
            log("  CPU wg jadra: 680%d0" % [0, 1, 2, 3, 4, 6][min(cpu, 5)])
            tour(sym, tag)
        else:
            shot(tag + "_blad")
    finally:
        finish(p, stop)
    return up

if __name__ == "__main__":
    SRC = os.path.abspath(sys.argv[1])
    os.makedirs(atosctl.SHOTS, exist_ok=True)
    log("TEST OBRAZU WYDANIA %s (%s)" % (os.path.basename(SRC), time.strftime("%Y-%m-%d %H:%M")))
    atos_dev.IMG = IMG
    # A: the same Hatari and arguments as tools/atos_dev.py, our BIOS build
    log("== A: Mega ST + TF536 (68030) + VOFA ET4000, BIOS ATOS")
    shutil.copyfile(SRC, IMG)
    sym = atosctl.load_symbols()
    p = atos_dev.start_hatari(window=False, rom=BIOS, cpulevel=3)
    stop = threading.Event(); threading.Thread(target=atos_dev.bridge, args=(stop,), daemon=True).start()
    try:
        up = atos_dev.wait_desktop(sym, timeout=200); log("  pulpit: %s" % ("TAK" if up else "NIE"))
        if up:
            tour(sym, "A")
    finally:
        finish(p, stop)
    ok = [up]
    ok.append(machine("B", "Mega ST + Aramis 060 + PCI Radeon 9000, BIOS ATOS", aramis_args(BIOS), 200))
    ok.append(machine("C", "Mega ST + Aramis 060 + PCI Radeon 9000, EmuTOS z PCI -> AUTO\\ATOSBOOT -> ATOS",
                      aramis_args(EMUTOS_PCI), 260, early=(6, "emutos_pci")))
    if os.path.exists(EMUTOS_ST):   # informacyjnie: EmuTOS w Hatari moze nie znac IDE TF536
        d = machine("D", "Mega ST + TF536 (68030) + ET4000, EmuTOS w ROM -> AUTO\\ATOSBOOT -> ATOS",
                    tf536_args(EMUTOS_ST), 260, early=(6, "emutos"))
        log("  D (informacyjnie, nie wchodzi do wyniku): %s" % ("OK" if d else "NIE WYSTARTOWAL"))
    log("WYNIK: " + ("PASS" if all(ok) else "FAIL"))
    open(os.path.join(atosctl.WORK, "RELEASE-TEST.TXT"), "w").write("\n".join(report) + "\n")
