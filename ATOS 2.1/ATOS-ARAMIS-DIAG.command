#!/bin/zsh
# Aramis 060 + PCI boot diagnosis (tools/aramis_diag.py).  Result: work/ARAMIS-DIAG.TXT.
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
python3 tools/aramis_diag.py 2>&1 | tee work/aramis-diag.out
