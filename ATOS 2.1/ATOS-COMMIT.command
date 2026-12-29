#!/bin/zsh
# Commit + push przygotowanego punktu pracy: sciezki z work/commit.list (jedna na linie,
# wzgledem katalogu repozytorium), opis z work/commit.msg.  Odmawia obrazow, archiwow
# i dokumentow prywatnych.  Wynik: work/COMMIT.TXT
cd -- "${0:A:h}/.."
W="ATOS 2.1/work"
exec > >(tee "$W/COMMIT.TXT") 2>&1
set -e
[[ -s "$W/commit.list" && -s "$W/commit.msg" ]] || { echo "brak commit.list / commit.msg"; exit 1; }
while IFS= read -r f; do [[ -n "$f" ]] && git add -- "$f"; done < "$W/commit.list"
if git diff --cached --name-only | grep -i -E '\.(img|st|msa|zip|rar|lzh|pdf|xlsx|tar\.gz|rom)$'; then
  echo "STOP: pliki binarne/prywatne w commicie - nic nie wyslano"; git reset -q; exit 1; fi
git diff --cached --stat | tail -15
git commit -q -F "$W/commit.msg"
git push origin main
echo "== wyslano $(git rev-parse --short HEAD)"
