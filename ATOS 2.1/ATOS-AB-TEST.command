#!/bin/zsh
# A/B kernel test in Hatari (tools/ab_test.py): promotion to KERNEL.BAK, then
# a damaged KERNEL.SYS must fall back to KERNEL.BAK.  Result: work/AB-TEST.TXT.
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
mkdir -p work
python3 tools/ab_test.py 2>&1 | tee work/ab-test.out
