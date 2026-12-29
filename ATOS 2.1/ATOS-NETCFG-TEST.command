#!/bin/zsh
# Konfiguracja TCP/IP: NET.CFG, NETWORK.APP, zmiana bez restartu (tools/netcfg_test.py) -> work/NETCFG-TEST.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
python3 tools/netcfg_test.py > work/netcfg-test.out 2>&1
python3 tools/net_test.py > work/net-test.out 2>&1
python3 tools/smb_test.py > work/smb-test.out 2>&1
echo "== KONIEC" >> work/netcfg-test.out
