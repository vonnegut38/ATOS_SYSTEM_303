#!/bin/zsh
# Publikacja ATOS 2.1-beta3 (28.12.2026), jednorazowo:
#  1. commit wybranych sciezek i push do github.com/vonnegut38/ATOS_SYSTEM_303 (main)
#  2. nowe repo github.com/vonnegut38/aramis060 z lokalnego aramis060/ (gh CLI)
#  3. Release v2.1-beta3 w ATOS_SYSTEM_303: obraz dysku (zip), BIOS, ATOSBOOT, SHA256
# Wynik: ATOS 2.1/work/PUBLIKUJ.TXT
cd -- "${0:A:h}/.."
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
exec > >(tee "ATOS 2.1/work/PUBLIKUJ.TXT") 2>&1
set -e
echo "== $(date '+%F %T') publikacja"

# --- 1. ATOS_SYSTEM_303 -------------------------------------------------------
git add -- README.md
git add -- docs/zrzuty/0[1-3]_*.png docs/zrzuty/0[5-9]_*.png docs/zrzuty/1*_*.png \
           docs/zrzuty/04_menedzer_procesow.png docs/zrzuty/aramis_*.jpg
git add -- "ATOS 2.1/CEL-SPRZETOWY.md" "ATOS 2.1/Makefile" "ATOS 2.1/main.c" \
           "ATOS 2.1/boot" "ATOS 2.1/hw" "ATOS 2.1/include" "ATOS 2.1/loader" "ATOS 2.1/ui" \
           "ATOS 2.1/linker" "ATOS 2.1/system" "ATOS 2.1/diag" "ATOS 2.1/config" "ATOS 2.1/tests" \
           "ATOS 2.1/docs"
git add -- "ATOS 2.1/tools"
git reset -q -- "ATOS 2.1/tools/STARDUST.command" "ATOS 2.1/tools/atos_stardust_host.py" \
                "ATOS 2.1/tools/install_stardust_shortcut.py" 2>/dev/null || true
for c in ATOS-DEV ATOS-040 ATOS-PERF ATOS-AB-TEST ATOS-040-TEST ATOS-RELEASE-TEST \
         ATOS-ARAMIS-DIAG ATOS-ARAMIS-FAULT POKAZ-NOWY-WYGLAD ATOS-PUBLIKUJ; do
  git add -- "ATOS 2.1/$c.command"
done
echo "-- do commita:"; git diff --cached --stat | tail -3
# zadnych obrazow, archiwow ani prywatnych dokumentow
if git diff --cached --name-only | grep -i -E '\.(img|st|msa|zip|rar|lzh|pdf|xlsx|tar\.gz|rom)$'; then
  echo "STOP: w commicie sa pliki binarne/prywatne - nic nie wyslano"; git reset -q; exit 1
fi
git commit -q -m "ATOS 2.1-beta3: PCI (Aramis 040/060, Radeon/GeForce), 68040/68060, jadro A/B, nowy pulpit, README i zrzuty

- PCI Plug and Play w BIOS-ie, sterowniki RADEON7K/RADEON9K/GF3 w \\SYSTEM\\DRV
- sterowniki PCI budowane dla 68020+ (libgcc z bezwzglednym JSR zatrzymywal 68060)
- 68060: emulacja MUL/DIV 64-bit i MOVEP; 68040: LC/EC040, kod jadra w TT-RAM
- jadro 68020+, KERNEL0.SYS dla 68000, KERNEL.BAK (A/B), zapis plikow odporny na reset
- pulpit: wiele okien, menu COPY/MOVE HERE, szybsze rysowanie
- README po polsku: sprzet, budowa, obraz CF, start z BIOS/TOS/EmuTOS/Aramis
- tools/release_test.py: test obrazu na 030+ET4000 i 060+Radeon (Hatari)"
git push origin main
echo "== ATOS_SYSTEM_303: wyslano $(git rev-parse --short HEAD)"

# --- 2. aramis060 -------------------------------------------------------------
if ! command -v gh >/dev/null; then echo "BRAK gh (GitHub CLI) - kroki 2 i 3 pominiete"; exit 0; fi
gh auth status >/dev/null 2>&1 || { echo "gh niezalogowany (gh auth login) - kroki 2 i 3 pominiete"; exit 0; }
VIS=$(gh repo view vonnegut38/ATOS_SYSTEM_303 --json visibility -q .visibility | tr 'A-Z' 'a-z')
if gh repo view vonnegut38/aramis060 >/dev/null 2>&1; then
  echo "aramis060 juz istnieje na GitHubie"
  (cd aramis060 && git remote get-url origin >/dev/null 2>&1 || git remote add origin https://github.com/vonnegut38/aramis060.git; git push -u origin HEAD:main)
else
  gh repo create vonnegut38/aramis060 --$VIS --source aramis060 --remote origin --push \
     --description "Aramis 060: karta 68060 + 3x PCI dla Atari Mega ST (KiCad, CPLD, loader, ATOS/EmuTOS)"
fi
echo "== aramis060: wyslano ($VIS)"

# --- 3. Release -----------------------------------------------------------------
R="ATOS 2.1/work/release-beta3"; mkdir -p "$R"
cp "ATOS 2.1/work/ATOS21_beta3_IDE_ACSI.img" "$R/"
cp "ATOS 2.1/build/bios_mste.bin" "$R/BIOS_ROM_E00000.bin"
cp "ATOS 2.1/build/system/ATOSBOOT.PRG" "ATOS 2.1/build/system/ATOSBIOS.IMG" "$R/"
cp "ATOS 2.1/docs/BETA3-CZYTAJ.TXT" "ATOS 2.1/docs/BETA3-ZMIANY.TXT" "$R/"
(cd "$R" && rm -f ATOS21_beta3_IDE_ACSI.img.zip && zip -9 -q ATOS21_beta3_IDE_ACSI.img.zip ATOS21_beta3_IDE_ACSI.img \
   && shasum -a 256 ATOS21_beta3_IDE_ACSI.img ATOS21_beta3_IDE_ACSI.img.zip BIOS_ROM_E00000.bin ATOSBOOT.PRG ATOSBIOS.IMG > SHA256SUMS.txt)
cat "$R/SHA256SUMS.txt"
gh release create v2.1-beta3 --repo vonnegut38/ATOS_SYSTEM_303 --target main \
   --title "ATOS 2.1-beta3 (28.12.2026) - PCI, 68040/68060" --notes-file "ATOS 2.1/docs/BETA3-ZMIANY.TXT" \
   "$R/ATOS21_beta3_IDE_ACSI.img.zip" "$R/BIOS_ROM_E00000.bin" "$R/ATOSBOOT.PRG" "$R/ATOSBIOS.IMG" \
   "$R/BETA3-CZYTAJ.TXT" "$R/SHA256SUMS.txt"
echo "== Release v2.1-beta3 gotowy"
