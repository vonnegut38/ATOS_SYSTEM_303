#!/bin/zsh
# Hatari Aramis (NetUSBee) -> test sieci -> test SMB.  Wyniki: work/NET-TEST.TXT, work/SMB-TEST.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
./ATOS-HATARI-BUILD.command
grep -q "== BUILD OK" work/hatari-build.out || exit 1
grep -q slirp work/hatari-build.out || exit 1
python3 tools/net_test.py > work/net-test.out 2>&1
python3 tools/smb_test.py > work/smb-test.out 2>&1
echo "== NET-ALL KONIEC" >> work/smb-test.out
