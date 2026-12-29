#!/bin/zsh
# Siec NetUSBee (tools/smb_test.py) -> work/SMB-TEST.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
python3 tools/smb_test.py 2>&1 | tee work/net-test.out
