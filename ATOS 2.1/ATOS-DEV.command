#!/bin/zsh
# Build ATOS, install it on a fresh copy of ATOS_AKTUALNY/ATOS.img and run it
# in Hatari (tools/atos_dev.py).  Add --perf to run the performance test.
# While it runs, tools/atosctl.py can drive and measure it (stats, ui, dbl ...).
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
mkdir -p work
python3 tools/atos_dev.py "$@" 2>&1 | tee work/atos-dev.out
