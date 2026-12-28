#!/bin/zsh
# Build + run ATOS in Hatari and run the desktop performance test with budgets.
# Result: work/PERF.TXT (PASS/FAIL per step), screenshot ../work/atos-shots/perf-end.png.
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
mkdir -p work
python3 tools/atos_dev.py --perf 2>&1 | tee work/atos-perf.out
