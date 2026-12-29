#!/usr/bin/env python3
r"""atos_dev - one command from source to a running, measured ATOS.

    python3 tools/atos_dev.py                  # build, fresh image copy, Hatari window
    python3 tools/atos_dev.py --perf           # ... then the performance test, then quit
    python3 tools/atos_dev.py --no-build --scenario my.txt

Steps:
  1. gmake TOS=1 (skip with --no-build)
  2. clone the base image (APFS clone, the original is never touched) and
     install KERNEL.SYS, DESKTOP.APP, FILEOPS.APP and config/system/MENU.CFG
  3. start Hatari (Mega ST + TF536 + ET4000, like the smoke test) with a
     command FIFO, console log in work/atos-dev-console.log
  4. bridge: lines written to work/atosctl.cmd (tools/atosctl.py) are fed to
     the FIFO; this is how tools and remote helpers drive the emulator
  5. wait for the desktop (kernel_desktop_pid), then run --scenario lines
     (atosctl actions) and/or --perf; screenshots go to ../work/atos-shots/
Ctrl+C or closing Hatari ends it.
"""
import argparse, os, shutil, subprocess, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, ".."))
sys.path.insert(0, HERE)
import atosctl  # noqa: E402

WORK = os.path.join(ROOT, "work")
BASE = os.path.abspath(os.path.join(ROOT, "..", "ATOS_AKTUALNY"))
IMG = "/tmp/atos-dev.img"
FIFO = "/tmp/atos-dev.fifo"
LOG = atosctl.LOG

def run(cmd, **kw):
    print("+", " ".join(cmd)); sys.stdout.flush()
    return subprocess.run(cmd, **kw)

def build():
    env = dict(os.environ, PATH="/usr/local/bin:/opt/homebrew/bin:" + os.environ.get("PATH", ""))
    with open(os.path.join(WORK, "atos-dev-build.log"), "w") as lf:
        r = subprocess.run(["gmake", "TOS=1", "-j8"], cwd=ROOT, stdout=lf, stderr=subprocess.STDOUT, env=env)
    if r.returncode:
        print(open(os.path.join(WORK, "atos-dev-build.log")).read()[-3000:])
        raise SystemExit("BUILD FAILED (work/atos-dev-build.log)")
    print("build OK")

def image(base_img, with_bak=True):
    if os.path.exists(IMG):
        os.unlink(IMG)
    run(["cp", "-c", base_img, IMG], check=True)
    inst = os.path.join(ROOT, "tools", "install_boot_sys.py")
    run([sys.executable, inst, IMG, os.path.join(ROOT, "build/system/KERNEL.SYS")], check=True, stdout=subprocess.DEVNULL)
    for app in ("DESKTOP.APP", "FILEOPS.APP", "SYSINFO.APP"):
        run([sys.executable, inst, IMG, os.path.join(ROOT, "build/system", app), "--directory", "SYSTEM/APP"],
            check=True, stdout=subprocess.DEVNULL)
    cfg = "/tmp/atos-dev-cfg"
    shutil.rmtree(cfg, ignore_errors=True); os.makedirs(cfg)
    shutil.copy(os.path.join(ROOT, "config/system/MENU.CFG"), cfg)
    if with_bak:
        # KERNEL.BAK = this kernel: the A/B promotion (a 300 KB copy 30 s after
        # the desktop starts) then has nothing to do and cannot skew a test.
        shutil.copy(os.path.join(ROOT, "build/system/KERNEL.SYS"), os.path.join(cfg, "KERNEL.BAK"))
    run([sys.executable, os.path.join(ROOT, "tools/install_tree.py"), IMG, "\\SYSTEM", cfg], check=True,
        stdout=subprocess.DEVNULL)

def start_hatari(window=True, rom=None, cpulevel=3):
    if os.path.exists(FIFO):
        os.unlink(FIFO)
    args = [os.path.join(BASE, "hatari"), "-c", os.path.join(BASE, "hatari.cfg"), "--cmd-fifo", FIFO,
            "--machine", "megast", "--cpulevel", str(cpulevel), "--cpuclock", "32", "--memsize", "4",
            "--tf536", "on", "--ttram", "64", "--graphics-card", "vofa", "--gfx-chip", "et4000",
            "--monitor", "rgb", "--mmu", "on", "--cpu-exact", "off", "--compatible", "off",
            "--fast-forward", "off", "--patch-tos", "false", "--statusbar", "false", "--borders", "false",
            "--zoom", "1", "--sound", "off", "--natfeats", "on", "--confirm-quit", "false",
            "--tos", rom or os.path.join(BASE, "BIOS.bin"), "--ide-master", IMG, "--acsi", "0=none"]
    args += os.environ.get("HATARI_EXTRA", "").split()
    if window:
        args.append("--window")
    env = dict(os.environ) if window else dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    lf = open(LOG, "w")
    p = subprocess.Popen(args, stdout=lf, stderr=subprocess.STDOUT, env=env, cwd=ROOT)
    for _ in range(200):
        if os.path.exists(FIFO):
            break
        time.sleep(0.05)
    return p

def bridge(stop):
    """work/atosctl.cmd -> Hatari FIFO; 'sleep N' lines pause; DONE file counts."""
    cmd, done, n = atosctl.CMD, atosctl.DONE, 0
    for f in (cmd, cmd + ".run"):
        if os.path.exists(f):
            os.unlink(f)
    fifo = open(FIFO, "w")
    while not stop.is_set():
        if os.path.exists(cmd):
            run_f = cmd + ".run"
            os.replace(cmd, run_f)
            for line in open(run_f).read().splitlines():
                if line.startswith("sleep"):
                    time.sleep(float(line.split()[1]))
                elif line.strip():
                    fifo.write(line + "\n"); fifo.flush()
            os.unlink(run_f)
            n += 1
            with open(done, "w") as f:
                f.write("DONE %d %d\n" % (n, int(time.time())))
        time.sleep(0.1)

def wait_desktop(sym, timeout=240):
    t0 = time.time()
    while time.time() - t0 < timeout:
        time.sleep(5)
        try:
            v = int.from_bytes(atosctl.read_mem(sym, "kernel_desktop_pid", 4), "big")
        except SystemExit:
            v = 0
        if v:
            print("desktop up after %.0f s (pid %d)" % (time.time() - t0, v), flush=True)
            # The desktop publishes its icons/menus (atos_ui) after the first
            # paint; tests that address items by name must wait for that.
            t1 = time.time()
            while time.time() - t1 < 90:
                try:
                    if atosctl.ui(sym)["items"]:
                        print("desktop ready after %.0f s" % (time.time() - t0), flush=True)
                        time.sleep(2)
                        return True
                except SystemExit:
                    pass
                time.sleep(2)
            print("warning: desktop published no UI items", flush=True)
            return True
    return False

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--no-build", action="store_true")
    ap.add_argument("--image", default=os.path.join(BASE, "ATOS.img"))
    ap.add_argument("--scenario", help="file with atosctl actions, one per line")
    ap.add_argument("--perf", action="store_true", help="run tools/atos_perf.py, then quit")
    ap.add_argument("--headless", action="store_true", help="no Hatari window")
    ap.add_argument("--cpulevel", type=int, default=3, help="3 = 68030 (default), 4 = 68040")
    ap.add_argument("--new-bios", action="store_true",
                    help="use the freshly built BIOS ROM (build/bios_mste.bin) instead of ATOS_AKTUALNY/BIOS.bin")
    a = ap.parse_args()
    os.makedirs(WORK, exist_ok=True)
    if not a.no_build:
        build()
    image(a.image)
    sym = atosctl.load_symbols()
    p = start_hatari(window=not a.headless, cpulevel=a.cpulevel,
                     rom=os.path.join(ROOT, "build", "bios_mste.bin") if a.new_bios else None)
    stop = threading.Event()
    th = threading.Thread(target=bridge, args=(stop,), daemon=True); th.start()
    rc = 0
    try:
        if not wait_desktop(sym):
            raise SystemExit("desktop did not come up (work/atos-dev-console.log)")
        if a.scenario:
            for line in open(a.scenario).read().splitlines():
                line = line.strip()
                if line and not line.startswith("#"):
                    print(">", line); sys.stdout.flush()
                    atosctl.send(atosctl.action_lines(sym, line.split()))
        if a.perf:
            import atos_perf
            rc = atos_perf.run(sym)
            atosctl.send(["hatari-shortcut quit"])
        print("Hatari running - close its window to finish.") if not a.perf else None
        p.wait()
    except KeyboardInterrupt:
        pass
    finally:
        stop.set()
        if p.poll() is None:
            p.terminate()
    sys.exit(rc)

if __name__ == "__main__":
    sys.stdout.reconfigure(line_buffering=True)
    main()
