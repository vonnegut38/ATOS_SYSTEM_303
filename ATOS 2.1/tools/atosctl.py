#!/usr/bin/env python3
r"""atosctl - drive and measure a running ATOS in Hatari by NAME, not by pixel.

    python3 tools/atosctl.py stats                 # performance page (atos_stats)
    python3 tools/atosctl.py ui                    # windows + named items (atos_ui)
    python3 tools/atosctl.py dbl "TOS"             # double-click the desktop icon TOS
    python3 tools/atosctl.py dbl "HWTEST" --in TOS # ... a row in the window titled TOS
    python3 tools/atosctl.py title "My Atari"      # click a window's title bar (raise it)
    python3 tools/atosctl.py drag HWTEST --in TOS --to "My Atari"
    python3 tools/atosctl.py shot pulpit           # screenshot -> Deepseek_test/work/atos-shots/pulpit.png
    python3 tools/atosctl.py measure 'title TOS'   # stats delta around an action

Talks to the Hatari started by tools/atos_dev.py: commands go to its command
file (work/atosctl.cmd, forwarded into Hatari's --cmd-fifo by the runner),
answers are read from Hatari's console log.  Kernel symbols come from
build/system/kernel.elf, so the tool always matches the kernel it runs.
The pages are described in include/atos_stats.h.
"""
import argparse, fcntl, json, os, re, struct, sys, time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
WORK = os.path.join(ROOT, "work")
CMD = os.environ.get("ATOS_CMD", os.path.join(WORK, "atosctl.cmd"))
DONE = CMD + ".done"
LOG = os.environ.get("ATOS_LOG", os.path.join(WORK, "atos-dev-console.log"))
SHOTS = os.environ.get("ATOS_SHOTS", os.path.abspath(os.path.join(ROOT, "..", "work", "atos-shots")))  # no spaces: Hatari splits arguments
ELF = os.environ.get("ATOS_ELF", os.path.join(ROOT, "build", "system", "kernel.elf"))
HIRES_HZ = 12300.0

# ---------------------------------------------------------------- symbols --
def load_symbols(path=ELF):
    d = open(path, "rb").read()
    shoff, = struct.unpack_from(">I", d, 0x20)
    shentsize, shnum, _ = struct.unpack_from(">HHH", d, 0x2E)
    secs = [struct.unpack_from(">IIIIIIIIII", d, shoff + i * shentsize) for i in range(shnum)]
    sym = {}
    for s in secs:
        if s[1] != 2:            # SHT_SYMTAB
            continue
        strtab = secs[s[6]]
        for o in range(s[4], s[4] + s[5], 16):
            nm, val, size, info, oth, shn = struct.unpack_from(">IIIBBH", d, o)
            e = d.index(b"\0", strtab[4] + nm)
            sym[d[strtab[4] + nm:e].decode()] = val
    return sym

# --------------------------------------------------------------- transport --
def send(lines, timeout=60.0):
    """Hand command lines to the runner's bridge and wait until it ran them.
    Serialised with a lock file: the runner and atosctl may send at once."""
    with open(CMD + ".lock", "a") as lk:
        fcntl.flock(lk, fcntl.LOCK_EX)
        try:
            return _send(lines, timeout)
        finally:
            fcntl.flock(lk, fcntl.LOCK_UN)

def _send(lines, timeout):
    d0 = open(DONE).read() if os.path.exists(DONE) else ""
    tmp = CMD + ".tmp"
    with open(tmp, "w") as f:
        f.write("\n".join(lines) + "\n")
    os.replace(tmp, CMD)
    t0 = time.time()
    while time.time() - t0 < timeout:
        time.sleep(0.2)
        if os.path.exists(DONE) and open(DONE).read() != d0 and not os.path.exists(CMD):
            return True
    raise SystemExit("atosctl: no answer from the runner (is tools/atos_dev.py running?)")

def read_mem(sym, name, length, extra_wait=0.4):
    a = sym[name]
    mark = "> m $%x-$%x" % (a, a + length)
    send(["hatari-debug m $%x-$%x" % (a, a + length), "sleep %.1f" % extra_wait])
    t = open(LOG, errors="replace").read()
    i = t.rfind(mark)
    if i < 0:
        raise SystemExit("atosctl: memory dump of %s not found in %s" % (name, LOG))
    out = bytearray()
    for line in t[i:].split("\n")[1:]:
        m = re.match(r"[0-9A-Fa-f]{8}: ((?:[0-9a-fA-F]{2} )+)", line)
        if not m:
            break
        out += bytes(int(x, 16) for x in m.group(1).split())
        if len(out) >= length:
            break
    return bytes(out[:length])

# ------------------------------------------------------------------ pages --
STATS_FIELDS = ("magic version size hires_hz ticks frames composes compose_t recompose_t deco_t "
                "cursor_t compose_last_t compose_max_t damage_px blit_px flush_calls flush_t "
                "flush_words flush_max_t batches batch_t batch_max_t text_t glyphs").split()
STATS_TAIL = "raises shows show_wait_last windows mem_free_tt mem_free_st".split()
STATS_SIZE = 4 * (len(STATS_FIELDS) + 32 + len(STATS_TAIL))
KIND = ["-", "BG", "FILL", "FRAME", "TEXT", "WINDOW", "BEVEL", "ICON", "ICON_RGB", "PATTERN",
        "TILE_GRID", "SAVE", "RESTORE", "13", "14", "15"]

def stats(sym):
    b = read_mem(sym, "atos_stats", STATS_SIZE)
    v = struct.unpack(">%dI" % (len(b) // 4), b)
    n = len(STATS_FIELDS)
    st = dict(zip(STATS_FIELDS, v[:n]))
    st["kind_t"] = list(v[n:n + 16]); st["kind_n"] = list(v[n + 16:n + 32])
    st.update(zip(STATS_TAIL, v[n + 32:]))
    if st["magic"] != 0x41535441 or st["size"] != STATS_SIZE:
        raise SystemExit("atosctl: atos_stats magic/size mismatch (kernel %d B, tool %d B)" % (st["size"], STATS_SIZE))
    return st

UI_WIN = struct.Struct(">hhHHHBBI24s")       # 40 bytes
UI_ITEM = struct.Struct(">hhHHHH16s")        # 28 bytes
UI_SIZE = 20 + 8 * UI_WIN.size + 8 + 64 * UI_ITEM.size

def ui(sym):
    b = read_mem(sym, "atos_ui", UI_SIZE)
    magic, version, size, seq, wn = struct.unpack_from(">5I", b, 0)
    if magic != 0x41545549 or size != UI_SIZE:
        raise SystemExit("atosctl: atos_ui magic/size mismatch")
    wins = []
    for k in range(min(wn, 8)):
        x, y, w, h, hd, fl, fo, own, t = UI_WIN.unpack_from(b, 20 + k * UI_WIN.size)
        wins.append(dict(x=x, y=y, w=w, h=h, handle=hd, flags=fl, focused=fo, owner=own,
                         title=t.split(b"\0")[0].decode("latin-1")))
    o = 20 + 8 * UI_WIN.size
    owner, cnt = struct.unpack_from(">2I", b, o)
    items = []
    for k in range(min(cnt, 64)):
        x, y, w, h, hd, kind, lab = UI_ITEM.unpack_from(b, o + 8 + k * UI_ITEM.size)
        items.append(dict(x=x, y=y, w=w, h=h, handle=hd, kind=kind,
                          label=lab.split(b"\0")[0].decode("latin-1")))
    return dict(seq=seq, windows=wins, owner=owner, items=items)

def window_for(u, handle):
    for w in reversed(u["windows"]):            # top first
        if w["owner"] == u["owner"] and w["handle"] == handle and (w["flags"] & 1):
            return w
    return None

def find_window(u, title):
    t = title.lower()
    for w in reversed(u["windows"]):
        if (w["flags"] & 1) and not (w["flags"] & 8) and w["title"].lower() == t:
            return w
    for w in reversed(u["windows"]):
        if (w["flags"] & 1) and not (w["flags"] & 8) and t in w["title"].lower():
            return w
    raise SystemExit("atosctl: no visible window titled %r" % title)

def visible_x(u, win, x0, x1, y):
    """Middle of the widest stretch of [x0, x1) on row y that no window above
    `win` covers, or None.  Clicks must land on what the user would see."""
    segs = [(x0, x1)]
    idx = next((i for i, w in enumerate(u["windows"]) if w is win), -1)
    for w in u["windows"][idx + 1:] if idx >= 0 else []:
        if not (w["flags"] & 1) or (w["flags"] & 8) or not (w["y"] <= y < w["y"] + w["h"]):
            continue
        a, b = w["x"], w["x"] + w["w"]
        segs = [s for (p, q) in segs for s in ((p, min(q, a)), (max(p, b), q)) if s[1] - s[0] > 0]
    if not segs:
        return None
    p, q = max(segs, key=lambda s: s[1] - s[0])
    return (p + q) // 2

def find_item(u, label, in_window=None):
    """Centre (x, y) on screen of an item by label; desktop icons/menus when
    in_window is None, otherwise rows/buttons of that window."""
    lab = label.lower()
    want = find_window(u, in_window) if in_window else None
    best = None
    for it in u["items"]:
        if it["label"].lower() != lab:
            continue
        if want is None:
            if it["handle"] == 0:
                return (it["x"] + it["w"] // 2, it["y"] + it["h"] // 2)
            continue
        w = window_for(u, it["handle"])
        if w is not None and w is want:
            y = w["y"] + 16 + it["y"] + it["h"] // 2
            x0 = w["x"] + max(it["x"], 0)
            x = visible_x(u, w, x0, min(x0 + it["w"], w["x"] + w["w"]), y)
            if x is None:
                raise SystemExit("atosctl: item %r is covered by another window" % label)
            best = (x, y)
            break
    if best is None:
        raise SystemExit("atosctl: no item %r%s" % (label, " in window %r" % in_window if in_window else ""))
    return best

# ------------------------------------------------------------------ input --
_seq = [int(time.time()) & 0xff]
def ev(sym, x, y, b, gap=0.1):
    _seq[0] = (_seq[0] + 1) & 0xff
    v = (x << 20) | (y << 10) | (b << 8) | _seq[0]
    return ["hatari-debug w $%x %s" % (sym["kdbg_test_mouse"], " ".join("$%02x" % q for q in v.to_bytes(4, "big"))),
            "sleep %.2f" % gap]

def click(sym, x, y, b=1, count=1):
    # Each state must survive one 50 Hz poll (20 ms); a double click must fit
    # the desktop's double-click window, so its four edges go out quickly.
    gap = 0.06 if count > 1 else 0.1
    out = ev(sym, x, y, 0) + ["sleep 0.3"]
    for _ in range(count):
        out += ev(sym, x, y, b, gap) + ev(sym, x, y, 0, gap)
    return out

def drag(sym, x0, y0, x1, y1, b=1, steps=6):
    out = ev(sym, x0, y0, 0) + ev(sym, x0, y0, b) + ["sleep 0.3"]
    for k in range(1, steps + 1):
        out += ev(sym, x0 + (x1 - x0) * k // steps, y0 + (y1 - y0) * k // steps, b) + ["sleep 0.15"]
    return out + ["sleep 0.5"] + ev(sym, x1, y1, 0)

def shot(name):
    try:
        os.makedirs(SHOTS, exist_ok=True)
    except OSError:
        pass        # ATOS_SHOTS may name the path on the Hatari host
    # Hatari's debugger splits arguments on spaces: keep the path space-free
    path = os.path.join(SHOTS, name + ".png")
    if " " in path:
        path = os.path.join("/tmp", "atos-shot-" + name + ".png")
    return ["hatari-debug screenshot " + path, "sleep 1"], path

# ------------------------------------------------------------- reporting --
def us(counts):
    return counts * 1e6 / HIRES_HZ

def stats_delta(a, b):
    d = {k: (b[k] - a[k]) & 0xffffffff for k in a if isinstance(a[k], int)}
    d["kind_t"] = [(y - x) & 0xffffffff for x, y in zip(a["kind_t"], b["kind_t"])]
    d["kind_n"] = [(y - x) & 0xffffffff for x, y in zip(a["kind_n"], b["kind_n"])]
    return d

def format_stats(s, title="atos_stats"):
    out = []
    print = out.append
    ms = lambda k: "%8.1f ms" % (us(s[k]) / 1000)
    print("== %s" % title)
    print("  composes %6d   compose %s  (recompose %s, chrome %s)" % (s["composes"], ms("compose_t"), ms("recompose_t"), ms("deco_t")))
    print("  flush    %6d   flush   %s  words %d" % (s["flush_calls"], ms("flush_t"), s["flush_words"]))
    print("  batches  %6d   drawing %s  text %s, %d glyphs" % (s["batches"], ms("batch_t"), ms("text_t"), s["glyphs"]))
    for k in range(16):
        if s["kind_n"][k]:
            print("    %-9s n=%4d  %8.1f ms" % (KIND[k], s["kind_n"][k], us(s["kind_t"][k]) / 1000))
    print("  raises %d, windows shown %d, damage %d px, blit %d px" % (s["raises"], s["shows"], s["damage_px"], s["blit_px"]))
    return out

def print_stats(s, title="atos_stats"):
    for line in format_stats(s, title):
        sys.stdout.write(line + "\n")

# ------------------------------------------------------------- commands --
def action_lines(sym, words):
    """One action ("dbl TOS", "title My Atari", "dbl HWTEST --in TOS" ...) as
    Hatari command lines.  Resolves names through a fresh atos_ui read."""
    verb, rest = words[0], words[1:]
    win = None
    if "--in" in rest:
        i = rest.index("--in"); win = " ".join(rest[i + 1:]); rest = rest[:i]
    to = None
    if "--to" in rest:
        i = rest.index("--to"); to = " ".join(rest[i + 1:]); rest = rest[:i]
    name = " ".join(rest)
    if verb == "wait":
        return ["sleep %s" % (name or "1")]
    if verb == "shot":
        return shot(name or "shot")[0]
    if verb == "key":
        return ["hatari-event keypress %s" % name, "sleep 0.2"]
    u = ui(sym)
    if verb == "title":
        w = find_window(u, name)
        x = visible_x(u, w, w["x"] + 22, w["x"] + w["w"] - 60, w["y"] + 8)
        if x is None:
            raise SystemExit("atosctl: title of %r is covered" % name)
        return click(sym, x, w["y"] + 8)
    if verb == "close":
        w = find_window(u, name)
        return click(sym, w["x"] + w["w"] - 10, w["y"] + 8)
    if verb in ("click", "dbl", "rclick"):
        x, y = find_item(u, name, win)
        return click(sym, x, y, 2 if verb == "rclick" else 1, 2 if verb == "dbl" else 1)
    if verb in ("drag", "rdrag"):
        x0, y0 = find_item(u, name, win)
        w = find_window(u, to)
        x1, y1 = w["x"] + w["w"] * 2 // 3, w["y"] + w["h"] * 2 // 3
        return drag(sym, x0, y0, x1, y1, 2 if verb == "rdrag" else 1)
    if verb == "at":                             # at X Y [dbl]
        xy = name.split()
        return click(sym, int(xy[0]), int(xy[1]), 1, 2 if len(xy) > 2 and xy[2] == "dbl" else 1)
    raise SystemExit("atosctl: unknown action %r" % verb)

def measure(sym, action, settle=3.0):
    a = stats(sym)
    send(action_lines(sym, action.split()) + ["sleep %.1f" % settle])
    b = stats(sym)
    return stats_delta(a, b)

def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("verb")
    ap.add_argument("args", nargs=argparse.REMAINDER)
    a = ap.parse_args(argv)
    sym = load_symbols()
    if a.verb == "stats":
        s = stats(sym); print_stats(s)
        print("  memory free: TT %d KB, ST %d KB" % (s["mem_free_tt"] // 1024, s["mem_free_st"] // 1024))
    elif a.verb == "ui":
        u = ui(sym)
        print("windows (bottom .. top), seq %d:" % u["seq"])
        for w in u["windows"]:
            print("  %-24s %4d,%-4d %4dx%-4d handle %-3d flags %d%s" % (w["title"], w["x"], w["y"], w["w"], w["h"],
                  w["handle"], w["flags"], "  [focus]" if w["focused"] else ""))
        print("items (%d):" % len(u["items"]))
        for it in u["items"]:
            print("  %-16s kind %d handle %-3d %d,%d %dx%d" % (it["label"], it["kind"], it["handle"], it["x"], it["y"], it["w"], it["h"]))
    elif a.verb == "measure":
        d = measure(sym, " ".join(a.args))
        print_stats(d, "delta: " + " ".join(a.args))
    elif a.verb == "json":
        print(json.dumps({"stats": stats(sym), "ui": ui(sym)}, indent=1))
    else:
        send(action_lines(sym, [a.verb] + a.args))

if __name__ == "__main__":
    main()
