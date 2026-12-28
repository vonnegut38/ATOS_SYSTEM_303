#!/bin/zsh
# ATOS 2.1-beta3: commit poprawionego README i Release v2.1-beta3 na
# github.com/vonnegut38/ATOS_SYSTEM_303 (GitHub API, dane logowania z git credential,
# tak jak git push; token nie jest wypisywany ani zapisywany).  Wynik: work/RELEASE-GH.TXT
cd -- "${0:A:h}/.."
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
exec > >(tee "ATOS 2.1/work/RELEASE-GH.TXT") 2>&1
set -e
REPO=vonnegut38/ATOS_SYSTEM_303; TAG=v2.1-beta3
git add -- README.md "ATOS 2.1/ATOS-RELEASE-GH.command"
git commit -q -m "README: licencje Aramis060 (CERN-OHL-S-2.0 / GPL / CC BY-SA), linki" || true
git push origin main
TOKEN=$(printf 'protocol=https\nhost=github.com\n\n' | git credential fill | sed -n 's/^password=//p')
[[ -n "$TOKEN" ]] || { echo "brak danych logowania gita dla github.com"; exit 1; }
api() { curl -sS -H "Authorization: token $TOKEN" -H "Accept: application/vnd.github+json" "$@"; }

R="ATOS 2.1/work/release-beta3"; mkdir -p "$R"
cp "ATOS 2.1/work/ATOS21_beta3_IDE_ACSI.img" "$R/"
cp "ATOS 2.1/build/bios_mste.bin" "$R/BIOS_ROM_E00000.bin"
cp "ATOS 2.1/build/system/ATOSBOOT.PRG" "ATOS 2.1/build/system/ATOSBIOS.IMG" "$R/"
cp "ATOS 2.1/docs/BETA3-CZYTAJ.TXT" "$R/"
(cd "$R" && rm -f ATOS21_beta3_IDE_ACSI.img.zip && zip -9 -q ATOS21_beta3_IDE_ACSI.img.zip ATOS21_beta3_IDE_ACSI.img \
  && shasum -a 256 ATOS21_beta3_IDE_ACSI.img ATOS21_beta3_IDE_ACSI.img.zip BIOS_ROM_E00000.bin ATOSBOOT.PRG ATOSBIOS.IMG > SHA256SUMS.txt)
cat "$R/SHA256SUMS.txt"; ls -l "$R"

BODY=$(python3 -c 'import json,sys; print(json.dumps({"tag_name":sys.argv[1],"target_commitish":"main",
 "name":"ATOS 2.1-beta3 (28.12.2026) - PCI, 68040/68060","body":open(sys.argv[2],encoding="latin-1").read()
 +"\nPliki: obraz dysku (zip, nagraj 1:1 na CF/SD >= 1 GB), BIOS do EPROM/Flash, ATOSBOOT.PRG + ATOSBIOS.IMG (start spod TOS/EmuTOS), instrukcja, SHA256.\nInstrukcja: README.md w repozytorium.\n",
 "draft":False,"prerelease":True}))' $TAG "ATOS 2.1/docs/BETA3-ZMIANY.TXT")
ID=$(api https://api.github.com/repos/$REPO/releases/tags/$TAG | python3 -c 'import json,sys;print(json.load(sys.stdin).get("id",""))')
if [[ -z "$ID" ]]; then
  ID=$(api -X POST https://api.github.com/repos/$REPO/releases -d "$BODY" | python3 -c 'import json,sys;d=json.load(sys.stdin);print(d.get("id",""));sys.stderr.write(str(d.get("message",""))+"\n")')
fi
[[ -n "$ID" ]] || { echo "nie udalo sie zalozyc Release"; exit 1; }
echo "Release id $ID"
for f in ATOS21_beta3_IDE_ACSI.img.zip BIOS_ROM_E00000.bin ATOSBOOT.PRG ATOSBIOS.IMG BETA3-CZYTAJ.TXT SHA256SUMS.txt; do
  echo "-> $f"
  api -X POST -H "Content-Type: application/octet-stream" --data-binary @"$R/$f" \
      "https://uploads.github.com/repos/$REPO/releases/$ID/assets?name=$f" \
    | python3 -c 'import json,sys;d=json.load(sys.stdin);print("   ",d.get("state") or d.get("message"),d.get("size",""))'
done
echo "== https://github.com/$REPO/releases/tag/$TAG"
