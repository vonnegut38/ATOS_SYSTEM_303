#!/bin/zsh
# Sesje (Shift+Alt+F10) na 060+Radeon 9000 i 030+ET4000 (tools/sessions_pci_test.py) -> work/SESSIONS-PCI.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
python3 tools/sessions_pci_test.py 2>&1 | tee work/sessions-pci.out
