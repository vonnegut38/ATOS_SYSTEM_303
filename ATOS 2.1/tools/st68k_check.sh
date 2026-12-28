#!/bin/zsh
# Boot check on a plain Mega ST (68000, no TT-RAM, mono) with the CURRENT
# build: a throw-away release dir with a fresh image, then smoke_test st-68000.
cd -- "${0:A:h}/.."
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
python3 - <<'P'
import sys; sys.path.insert(0, "tools"); import atos_dev
atos_dev.IMG = "/tmp/st68k-rel/ATOS_IDE_ACSI.img"
import os, shutil; shutil.rmtree("/tmp/st68k-rel", ignore_errors=True); os.makedirs("/tmp/st68k-rel")
atos_dev.image(os.path.join(atos_dev.BASE, "ATOS.img"))
# the frozen 68000 kernel: on a 68000 the BIOS boots \SYSTEM\KERNEL0.SYS
import subprocess
k0 = os.path.join(atos_dev.ROOT, "..", "ATOS_68000_OSTATNIA_2026-12-04", "binaria", "KERNEL0.SYS")
d = "/tmp/st68k-k0"; shutil.rmtree(d, ignore_errors=True); os.makedirs(d); shutil.copy(k0, d)
subprocess.run([sys.executable, os.path.join(atos_dev.ROOT, "tools/install_tree.py"), atos_dev.IMG, "\\SYSTEM", d], check=True)
P
# symbols of the kernel that really runs there (the 68000 one)
export SMOKE_ELF="${0:A:h}/../../ATOS_68000_OSTATNIA_2026-12-04/binaria/kernel.elf"
python3 tools/smoke_test.py /tmp/st68k-rel --only st-68000 2>&1 | tail -15
cat /tmp/st68k-rel/logs/SMOKE.TXT 2>/dev/null
