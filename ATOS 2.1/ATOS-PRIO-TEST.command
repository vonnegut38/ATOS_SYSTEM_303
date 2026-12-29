#!/bin/zsh
# Priorytety planisty: PRIOTEST.APP na 060+Radeon i 030+ET4000 (tools/prio_test.py) -> work/PRIO-TEST.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
python3 tools/prio_test.py 2>&1 | tee work/prio-test.out
