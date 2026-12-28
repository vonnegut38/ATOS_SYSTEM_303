#!/bin/zsh
# Test of the release image in three machines (tools/release_test.py):
# TF536 030 + ET4000, Aramis 060 + PCI Radeon (ATOS BIOS), Aramis 060 with
# EmuTOS-PCI -> \AUTO\ATOSBOOT -> ATOS.  Result: work/RELEASE-TEST.TXT + screenshots.
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
mkdir -p work
python3 tools/release_test.py work/ATOS21_beta3_IDE_ACSI.img 2>&1 | tee work/release-test.out
