#!/usr/bin/env python3
"""Boot the MACHINE_ATOS world image through ATOS's RAM-TOS loader.

The image is built separately (see docs/TOSBOX-PLAN-20261025.md):

    make 256 ELF=1 DEF='-DTARGET_PRG -DMACHINE_ATOS -DATOS_SELFTEST \
                       -DATOS_HOST_OBJ=atos_selfhost_table'

and installed as \\SYSTEM\\EMUTOS.IMG with BIOS.CFG auto_tos=1 and
boot-device 2 / boot-id 128 (the loader scans the SYSTEM directory of the
boot device, and this test image boots from IDE unit 0).

Screenshots land under atos2-tools/shots/world/ (a path without spaces:
Hatari's debugger splits the path on whitespace).
"""
import sys, time
sys.path.insert(0, "/Users/xxx/Documents/Deepseek_test/ATOS 2.1/atos2-tools")
from atos2_auto import Hatari
P="/Users/xxx/Documents/Deepseek_test/ATOS 2.1"; HB="/Users/xxx/Documents/Deepseek_test/atari-030-port/hatari-tf536"
IMG=P+"/work/world-test.img"; OUT="/Users/xxx/Documents/Deepseek_test/atos2-tools/shots/world"
E=["--machine","megast","--cpulevel","3","--cpuclock","32","--memsize","4","--ttram","64","--tf536","on",
   "--graphics-card","vofa","--gfx-chip","et4000","--mono","--ide-master",IMG]
for i in range(8): E+=["--acsi","%d=none"%i]
h=Hatari(P,log=P+"/work/hatari-world3.log",window=False,image=IMG,binary=HB,cfg=True,extra=E,render=True)
try:
    prev=0
    for t in (3,5,8,12):
        time.sleep(t-prev); prev=t
        ok=h.screenshot(OUT+"/w%02d.png"%t, settle=0.8)
        print("t=%ds shot=%s alive=%s" % (t, ok, h.proc.poll() is None), flush=True)
finally:
    print("rc", h.close(), flush=True)
