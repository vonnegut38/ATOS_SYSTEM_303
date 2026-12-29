#!/bin/zsh
# Izolacja pamieci MMU (tools/mmu_test.py) -> work/MMU-TEST.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
python3 tools/mmu_test.py 2>&1 | tee work/mmu-test.out
