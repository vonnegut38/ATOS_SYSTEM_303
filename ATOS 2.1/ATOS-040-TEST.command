#!/bin/zsh
# Boot ATOS on a 68040 in Hatari (tools/cpu040_check.py).  Result: work/CPU040.TXT.
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
mkdir -p work
python3 tools/cpu040_check.py 2>&1 | tee work/cpu040.out
