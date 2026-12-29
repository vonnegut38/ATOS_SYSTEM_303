#!/bin/zsh
# Test regresji na obrazie z biezacego build/ (work/ATOS-TEST.img)
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
python3 tools/release_test.py work/ATOS-TEST.img 2>&1 | tee work/release-test.out
