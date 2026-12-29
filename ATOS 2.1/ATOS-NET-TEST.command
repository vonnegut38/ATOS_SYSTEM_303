#!/bin/zsh
# Siec NetUSBee (tools/net_test.py) -> work/NET-TEST.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
python3 tools/net_test.py 2>&1 | tee work/net-test.out
