# ATOS DEMOS — paczka efektów (2026-10-22, diagnoza 2026-10-23)

## Zawartość

`\DEMOS` (folder na dysku, ikona **DEMOS** na pulpicie):

| plik | efekt | rozmiar | metoda |
|---|---|---|---|
| PLASMA.APP | spirala/zoom/rotator | 160×100 | wzór + paleta 236..251, ~40 fps |
| TUNNEL.APP | tunel | 160×100 | wzór + paleta, ~40 fps |
| FLAMES.APP | ogień | 160×100 | symulacja ognia + BLIT8, ~20 fps |
| ROTOZOOM.APP | obrót+zoom tekstury | 160×100 | próbkowanie + BLIT8, ~20 fps |
| SCALER.APP | skalowanie | 160×100 | próbkowanie + BLIT8, ~20 fps |
| WOBBLE.APP | deformacja falkowa | 160×100 | próbkowanie + BLIT8, ~20 fps |

Wszystkie korzystają z `ATOS_CALL_BLIT8` i palety 236..251 (TOS), więc
UI/ikony nie zmieniają kolorów.  Rozmiary obrazów po naprawie (2026-10-23):

| plik | bajty |
|---|---|
| PLASMA.APP | 2093 |
| TUNNEL.APP | 2077 |
| FLAMES.APP | 1705 |
| ROTOZOOM.APP | 2133 |
| SCALER.APP | 1991 |
| WOBBLE.APP | 1967 |

## Folder na pulpicie

Desktop obsługuje wpis typu folder w `LAUNCH.CFG`:
`DEMOS=*D\DEMOS`; ikona `ICON_FOLDER`; klik otwiera file window tego
katalogu. `\DEMOS` tworzy `tools/img_mkdir.py` (FAT16).

## Build i instalacja

`make TOS=1 demos` buduje `build/system/DEMO_*.APP`, a całą paczkę wgrywa
jeden instalator (tworzy `\DEMOS`, kopiuje sześć plików, dopisuje
`DEMOS=*D\DEMOS` do `LAUNCH.CFG` i pozycję ikony do `DESKTOP.CFG`):

```sh
make TOS=1 demos
python3 tools/install_demos.py obraz.img --verify
# albo:
make demos-image IMG=obraz.img
```

Instalator jest idempotentny (drugie uruchomienie nic nie duplikuje) i po
`--verify` porównuje rozmiary wgranych plików z `build/system`.  Obraz musi
być z bieżącego drzewa: efekty wymagają syscalli `BLIT8` (89) i `PALETTE` (90);
starsze obrazy (np. `ATOS_AKTUALNY/ATOS.img`, KERNEL 463 834 B) ich nie mają.

## Stan testów (2026-10-23)

- folder/ikona: działa (zrzut `folder-icon.png`),
- file window listuje aplikacje (`folder-open.png`),
- start SYSINFO z tego samego file window działa (`demos-sysinfo.png`),
- start **wszystkich sześciu** efektów z file window: **działa** — okno
  wstaje, BLIT8/PALETTE rosną, brak wyjątku CPU, okno zamyka się przez X
  (WCLS, status 0) — `test-demos-start.py` **35/35 PASS**; zrzuty
  `demos-flames.png`, `demos-plasma.png`, `demos-rotozoom.png`,
  `demos-scaler.png`, `demos-tunnel.png`, `demos-wobble.png`,
- ślad etapów startu: `\FXT0.TXT`..`\FXT9.TXT` dochodzi do `READY`
  (`FXTRACE.APP`, zrzut `demos-probe.png`).

## Korekta 160x100 (2026-10-22)

Wszystkie efekty są 160×100 i korzystają z **statycznego bufora**
(bez `ATOS_CALL_ALLOC`). PLASMA/TUNNEL animują tylko paletę (~40 fps),
pozostałe liczą 16 tys. pikseli/klatkę (~20 fps).  To NIE było przyczyną
braku okna — patrz niżej.

## Diagnoza: „STARTED, ale okno nie wstaje” (2026-10-23)

Objaw z 2026-10-22: proces `STARTED`, okno się nie pojawia, ślad `FXT0..`
nie powstaje.  Folder, file window i 160×100 były niewinne.

### Przyczyna

`build/system/DEMO_*.APP` były linkowane **bez `build/system/app_math.o`**:

```make
# przed naprawą
$(CC) ... -o build/system/demo_$*.elf $(filter %.o,$^) -lgcc
#                        ^ tylko gui_app_runtime.o + demo_$*.o
```

Linker brał więc z `-lgcc` stockowe `__divsi3`/`__umodsi3`/`__mulsi3`.
Te pomocniki nie są PC-relative: wołają się **absolutnym** `jsr`:

```
__divsi3:  jsr 0x660   <__udivsi3>     ; adres z linku, nie base+0x660
```

Obraz `.APP` jest linkowany pod adres 0 i ładowany przez jądro pod
dowolnym adresem heapu (bez relokacji).  Pierwsze dzielenie w efekcie
skakało więc do niskiej pamięci.  Zapis jądra z rozbiegu
(`kdbg_uf_*`, odczyt przez `hatari-debug`):

| licznik | wartość | znaczenie |
|---|---|---|
| `kdbg_uf_count` | 1 | proces padł na wyjątku CPU |
| `kdbg_uf_vector` | 11 | Line 1010 emulator (śmieci pod 0x724) |
| `kdbg_uf_pc` | 0x724 | cel absolutnego `jsr`, nie `base+0x724` |
| `kdbg_uf_image` | 0x11fe4a0 | baza obrazu w heapie |
| `kdbg_uf_savedpc` | `base+0x20` | `app_entry` — żadnego syscallu po starcie |

W `demofx.c` pierwsze dzielenie jest w `draw_static()` → `atan2_8()`
(`32*ay/ax`), czyli **po** `GFX_WINDOW`, ale w tej samej klatce.  Jądro
zamyka okna wychodzącego procesu (`kernel_wm_close_pid`), więc okno
powstawało i natychmiast znikało — wizualnie „app_main nie doszedł do
okna”.  Działająca PLASMA (`system/plasma.c` → `PLASMA.APP`) ma w Makefile
`app_math.o`, dlatego startowała z docka poprawnie.

### Dlaczego ślad `FXT` nie powstawał

Doraźna sonda z 2026-10-22 liczyła `n % 10` **przed** pierwszym zapisem
pliku — ginęła więc na tym samym `__umodsi3`, zanim zapisała `FXT0`.
Dodatkowo wpisywała cyfrę etapu pod indeks 5 (`'.'`) zamiast 4, więc
nazwa wychodziła `\FXT00TXT`.  To nie był brak startu aplikacji, tylko
usterka samej sondy.

### Naprawa

1. `Makefile`: `DEMO_%.APP` linkuje `app_math.o`; `$(DEMO_APPS)` jest
   w liście celów przebudowywanych po zmianie `app_math.o`.
2. `tools/check_gui_apps.py`: bramka PIC obejmuje teraz `PLASMA`,
   `DEMO_PLASMA/TUNNEL/FLAMES/ROTOZOOM/SCALER/WOBBLE` i `FXTRACE`;
   z reguły `DEMO_%.APP` usunięto `|| true`, więc błąd jest widoczny
   od razu, a `make check` (`check-gui-apps`) buduje i sprawdza efekty.
3. `system/fxtrace.c` + `make fxprobe` → `FXTRACE.APP`: sonda startu
   zapisująca `\FXTn.TXT` po każdym etapie.  Sama nie używa dzielenia
   ani modulo (etap < 10), żeby nie mogła paść na tym, co diagnozuje.

Bramka `check_gui_apps.py` wykrywa dokładnie tę klasę błędu: dla każdego
`jsr`/`jmp` w obrazie wymaga celu rejestrowego (`%aN`), czyli braku
adresu absolutnego.

### Weryfikacja

`display-demo/test-demos-start.py` (Hatari + cmd-fifo, kopia obrazu,
bez udziału użytkownika) — 9/9 PASS:

| krok | wynik |
|---|---|
| klik ikony DEMOS + Enter → file window | OK |
| sześć efektów: okno, BLIT8↑, PALETTE↑, brak `kdbg_uf_*` | 6/6 OK |
| każde okno zamyka się przez X (WCLS, status 0) | 6/6 OK |
| zrzuty `demos-{flames,plasma,rotozoom,scaler,tunnel,wobble}.png` | OK |
| FXTRACE: `FXT0..FXT9` = ENTER…READY | OK |
| SYSINFO z tego samego file window | OK (`demos-sysinfo.png`) |

Razem **35/35 PASS** (`test-demos-start.py`).  Test wgrywa sześć aplikacji
przez produkcyjny `tools/install_demos.py`, więc przy okazji sprawdza
instalator.

Etapy `FXTRACE` (zapisane pliki, każdy ~1 s na sklonowanym obrazie):
`ENTER, GFX, GUI, KEYS, MODE, WINDOW, TITLE, CONTENT, BLIT8, READY`.
Gdyby start znowu się psuł, najwyższy plik `FXTn` wskazuje krok, na którym
proces stanął.

## Pokaz w Hatari (2026-10-23, 1024×768)

`display-demo/demo-manual.img` ma już naprawione `\DEMOS\*.APP` (sześć
plików, rozmiary z tabeli wyżej).  Widoczne okno emulatora:

```sh
display-demo/hatari-scalony-20261017 \
  -c ATOS_AKTUALNY/hatari.cfg --machine megast --cpulevel 3 --cpuclock 32 \
  --memsize 4 --ttram 64 --tf536 on --graphics-card vofa --gfx-chip et4000 \
  --fast-forward off --ide-master display-demo/demo-manual.img \
  --tos ATOS_AKTUALNY/BIOS.bin --patch-tos false --mmu off --window \
  --statusbar false --borders false --sound 44100 --natfeats on \
  --cmd-fifo /tmp/show.fifo
```

(`--cmd-fifo` służy tylko do wstrzykiwania kliknięć i zrzutów; bez niego
wystarczy klikać myszą.)

Przebieg pokazu: ikona **DEMOS** → file window `\DEMOS` → **PLASMA.APP**.
Na żywo (1024×768): `kdbg_blit8_calls=1`, `kdbg_palette_calls` rośnie
(~1300 po kilkunastu sekundach), `kdbg_uf_count=0`, proces żyje —
zrzuty [show-folder.png](display-demo/show-folder.png) i
[show-plasma.png](display-demo/show-plasma.png).

### Sterowanie testowe (pułapka harnessu)

- `stress_atos.Session.click()`/`mouse()` ustawiają `mouse_scripted=1`,
  a `handle_mouse()` **ignoruje** wtedy zdarzenia — te kliknięcia nie
  docierają do pulpitu.  Do wstrzykiwania służy `inject()` (mailbox
  `kdbg_test_mouse`, jeden zapis = jedno zdarzenie).
- Dwuklik myszy zależy od `DBL_TICKS` (~0,98 s **czasu emulowanego**);
  przy 1024×768 bywa niestabilny.  Dlatego test i pokaz używają ścieżek
  deterministycznych: **klik + Enter** (ikona → `icon_activate`) oraz
  **prawy klik + Enter** (wiersz file window → menu OPEN → `fb_activate`).

### Pliki zmienione / dodane

- `ATOS 2.1/Makefile` — link `app_math.o` + wpis w bramce PIC,
- `ATOS 2.1/tools/check_gui_apps.py` — efekty i sonda w bramce PIC,
- `ATOS 2.1/system/demofx.c` — komentarz o wymaganym `app_math.o`,
- `ATOS 2.1/system/fxtrace.c` — nowa sonda etapów (`make fxprobe`),
- `ATOS 2.1/tools/install_demos.py` — instalator paczki (`make demos-image`),
- `display-demo/test-demos-start.py` — regresja startu z file window,
- zrzuty: `demos-boot.png`, `demos-filewin.png`, `demos-plasma.png`,
  `demos-probe.png`, `demos-sysinfo.png`, `show-folder.png`,
  `show-plasma.png` (1024×768).
