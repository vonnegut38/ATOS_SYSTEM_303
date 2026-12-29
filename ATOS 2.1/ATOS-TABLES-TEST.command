#!/bin/zsh
# Tablice jadra + priorytety (tools/tables_test.py) na 060+Radeon i 030+ET4000 -> work/TABLES-TEST.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
ONLY060=${ONLY060:-} python3 tools/tables_test.py 2>&1 | tee work/tables-test.out
