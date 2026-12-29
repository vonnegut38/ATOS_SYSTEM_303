#!/bin/zsh
# STRESS.APP w Hatari (tools/stress_test.py) -> work/STRESS-TEST.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
python3 tools/stress_test.py 2>&1 | tee work/stress-test.out
