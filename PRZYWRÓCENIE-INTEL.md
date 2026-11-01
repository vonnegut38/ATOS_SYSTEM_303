# Przywrócenie pracy na Macu Intel (i9) — po przeprowadzce z M1

Stan na 2026-11-01, `HEAD = a0c9661` (+ niezacommitowane poprawki ścieżek).

## 1. Co jest KOMPLETNE w `Documents/Deepseek_test`

Sprawdzone:

| element | stan |
|---|---|
| repo git | ✅ 274 commity, `HEAD` `a0c9661`, historia kompletna |
| źródła ATOS 2.1 | ✅ `system/`, `port/emutos/` (EmuTOS + patch 20 plików), `tools/`, `Makefile` |
| buildy | ✅ `build/system/KERNEL.SYS` (262 763 B), `build/bios_mste.bin`, aplikacje, `STTOS.IMG` |
| obrazy testowe | ✅ 19 obrazów `.img` w `ATOS 2.1/work/` + `ATOS_AKTUALNY/ATOS.img` (+ backup) — wszystkie jako klony APFS (realnie ~1 MB każdy) |
| dokumentacja | ✅ `docs/STAN-20261031.md`, `TOSBOX-*.md`, `TRYB-ST.md`, `MENU-EMUDESK-20261029.md` |
| źródło patched Hatari | ✅ `atari-030-port/hatari-src/` (TF536 + VOFA + ET4000) |
| rozmowy | ✅ `~/.dsh/sessions/--Users-xxx-Documents-Deepseek_test--` (112 plików) + kopia na ADATA |

Razem ~3,6 GB (obrazy to klony; na kopii ADATA zajmują pełne 18 GB).

## 2. Co PSUJE zmiana architektury (M1 → Intel i9)

### a) Toolchain m68k — był w `/opt/homebrew` (ARM)

Na Intelu Homebrew jest w `/usr/local`. Objawy: `make TOS=1` kończy się
`objdump: error: can't find target m68k` i błędem `check_gui_apps.py`.

Naprawa (bottled, ~2 min):

```bash
brew install m68k-elf-binutils m68k-elf-gcc      # 2.47 / 16.2.0 — te same wersje co w projekcie
```

### b) Hatari — binarki są `arm64`

```
atari-030-port/hatari-tf536        → arm64  → "Bad CPU type in executable"
display-demo/hatari-scalony-*      → arm64 (wrapper + binarka)
ATOS_AKTUALNY/hatari               → arm64
```

Trzeba **zbudować patched Hatari pod x86_64** ze źródeł w repo:

```bash
brew install sdl2 cmake                    # zależności
cd atari-030-port/hatari-src
cmake -B build -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_OSX_ARCHITECTURES=x86_64 \
      -DENABLE_SDL2=ON -DCMAKE_PREFIX_PATH="$(brew --prefix sdl2)"
cmake --build build -j8
# wynik: build/src/hatari
```

(Uwaga: `atari-030-port/VOFA-VGA-SPEC.md` podaje `-DCMAKE_OSX_ARCHITECTURES=arm64`
— na Intelu musi być `x86_64`.)

### c) Ścieżki `/opt/homebrew` w skryptach — **już naprawione**

29 wystąpień w 17 plikach (`run-tf536.sh`, `run-atos2.sh`, `work/build_*.py`,
`work/*.command`, `atos2-tools/scenario_req_per_frame.py`, `PRE2-ATOS/*.command`)
zamienione na `/usr/local`. Pozostało 0.

### d) Brak `PIL` (do zrzutów/przeliczania obrazów)

```bash
python3 -m pip install --user pillow
```

## 3. Kolejność przywracania

1. `brew install m68k-elf-binutils m68k-elf-gcc`
2. `cd "ATOS 2.1" && make TOS=1` → musi dać `exit 0` i `build/system/KERNEL.SYS`
3. `brew install sdl2 cmake` + build Hatari (punkt 2b)
4. podmiana ścieżek do binarki Hatari w launcherch (`atari-030-port/hatari-tf536`
   to skrypt-opakowanie; wskazać nowy `build/src/hatari`)
5. test: `work/URUCHOM-ATOS-AURORA.command` → pulpit AURORA, potem Stardust

## 4. Czego NIE trzeba przenosić

- obrazy `.img` i buildy są w repo ✓
- ustawienia Hatari użytkownika (`~/Library/Application Support/Hatari/hatari.cfg`)
  — na nowym Macu mogą być inne; projekty używają własnych plików `atos2.cfg`,
  `atos-joy.cfg`, więc to nie przeszkadza
- sesje rozmów są w `~/.dsh/` (i w kopii na ADATA)
