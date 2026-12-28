#!/bin/zsh
# ATOS in Hatari with a 68040 (our setup: Mega ST + TF536 ALT-RAM/IDE + VOFA
# ET4000, fresh build and BIOS).  Hatari runs the CPU at 8/16/32 MHz only:
# 32 MHz here.  Close the Hatari window to finish.
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
mkdir -p work
python3 tools/atos_dev.py --cpulevel 4 --new-bios 2>&1 | tee work/atos-dev.out
