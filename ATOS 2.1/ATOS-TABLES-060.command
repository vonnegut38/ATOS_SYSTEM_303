#!/bin/zsh
# Jak ATOS-TABLES-TEST, tylko 060+Radeon (szybciej)
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
ONLY060=1 python3 tools/tables_test.py 2>&1 | tee work/tables-test.out
