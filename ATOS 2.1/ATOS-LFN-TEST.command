#!/bin/zsh
# Dlugie nazwy (VFAT) + serwer SMB: obraz testowy, test SMBD w Hatari, testy sieci -> work/LFN-ALL.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
S=work/LFN-ALL.TXT
echo "== $(date '+%F %T') start" > $S
bash tools/mk_test_image.sh >> $S 2>&1
for t in smbd net smb netcfg; do
  python3 tools/${t}_test.py > work/${t}-test.out 2>&1
  echo "$t: $(grep '^WYNIK' work/${t}-test.out | tail -1)" >> $S
done
echo "== $(date '+%F %T') koniec" >> $S
