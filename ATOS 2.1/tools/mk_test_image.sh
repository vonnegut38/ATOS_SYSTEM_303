#!/bin/sh
# Swiezy obraz testowy z build/ (jak obraz wydania) -> work/ATOS-TEST.img
set -e
cd "$(dirname "$0")/.."
T=${TMPDIR:-/tmp}/atos-testimg; rm -rf "$T"; mkdir -p "$T"
python3 tools/mk_release_image.py --source ../ATOS_AKTUALNY/ATOS.img --build build \
  --out "$T/ATOS-TEST.img" --stage "$T/stage" --version 2.1-dev \
  --changes docs/BETA3-ZMIANY.TXT --readme docs/BETA3-CZYTAJ.TXT > "$T/log" 2>&1 || { tail -20 "$T/log"; exit 1; }
grep WYNIK "$T/log" | tail -1
cp "$T/ATOS-TEST.img" work/ATOS-TEST.img
