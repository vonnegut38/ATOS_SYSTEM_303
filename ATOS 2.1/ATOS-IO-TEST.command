#!/bin/zsh
# Odczyt porcjami (tools/io_test.py) -> work/IO-TEST.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
python3 tools/io_test.py 2>&1 | tee work/io-test.out
