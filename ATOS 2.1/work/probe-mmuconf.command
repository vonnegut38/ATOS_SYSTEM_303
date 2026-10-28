#!/bin/bash
cd "$(dirname "$0")"
echo "Probe: zapis swiata do kontrolera pamieci \$ffff8001 (ok. 1 min)..."
python3 probe_mmuconf.py "$@"
echo
echo "Wynik zapisany w: $(pwd)/probe-mmuconf.result.txt  (mozesz zamknac okno)"
