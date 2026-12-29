#!/bin/zsh
# Commit i push README.md (PL) + README.en.md (EN) do ATOS_SYSTEM_303.  Wynik: work/README-PUSH.TXT
cd -- "${0:A:h}/.."
exec > >(tee "ATOS 2.1/work/README-PUSH.TXT") 2>&1
set -e
git add -- README.md README.en.md "ATOS 2.1/ATOS-README-PUSH.command" "ATOS 2.1/ATOS-OPIS-GH.command"
git diff --cached --stat
git commit -q -m "README: wersja angielska (README.en.md) i rozdzial o wielozadaniowosci (PL/EN)"
git push origin main
echo "== wyslano $(git rev-parse --short HEAD)"
