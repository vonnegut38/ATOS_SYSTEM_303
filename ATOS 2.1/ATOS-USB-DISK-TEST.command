#!/bin/zsh
# Pendrive na NetUSBee (tools/usb_disk_test.py) -> work/USB-DISK-TEST.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
python3 tools/usb_disk_test.py 2>&1 | tee work/usb-disk-test.out
