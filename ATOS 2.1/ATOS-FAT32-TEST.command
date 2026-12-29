#!/bin/zsh
# MBR + FAT32 (tools/fat32_test.py) -> work/FAT32-TEST.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
python3 tools/fat32_test.py 2>&1 | tee work/fat32-test.out
