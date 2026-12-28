#!/bin/zsh
# Aramis 060 + PCI: dump the kernel fault (tools/aramis_fault.py) -> work/ARAMIS-FAULT.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
python3 tools/aramis_fault.py 2>&1 | tee work/aramis-fault.out
