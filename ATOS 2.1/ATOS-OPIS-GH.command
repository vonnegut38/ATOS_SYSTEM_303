#!/bin/zsh
# Aktualizacja opisu i tematow repozytorium ATOS_SYSTEM_303 (GitHub API, dane z git credential).
cd -- "${0:A:h}/.."
exec > >(tee "ATOS 2.1/work/OPIS-GH.TXT") 2>&1
TOKEN=$(printf 'protocol=https\nhost=github.com\n\n' | git credential fill | sed -n 's/^password=//p')
api() { curl -sS -H "Authorization: token $TOKEN" -H "Accept: application/vnd.github+json" "$@"; }
api -X PATCH https://api.github.com/repos/vonnegut38/ATOS_SYSTEM_303 \
  -d '{"description":"ATOS 2.1 - system dla Atari Mega ST z 68030/68040/68060 (TF536, PAK68/3, Aramis 060 + PCI Radeon/GeForce, ET4000/VOFA): BIOS, jadro, kompozytor okien, pulpit, aplikacje, EmuTOS"}' \
  | python3 -c 'import json,sys;d=json.load(sys.stdin);print("opis:",d.get("description") or d.get("message"))'
api -X PUT https://api.github.com/repos/vonnegut38/ATOS_SYSTEM_303/topics \
  -d '{"names":["operating-system","retrocomputing","m68k","atari-st","atari-mega-st","mc68030","mc68040","mc68060","pci","radeon","et4000","tf536","emutos"]}' \
  | python3 -c 'import json,sys;d=json.load(sys.stdin);print("tematy:",d.get("names") or d.get("message"))'
