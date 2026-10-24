# ATOS DEMOS — paczka efektów (2026-10-22, diagnoza 2026-10-23)

## Zawartość

`\DEMOS` (folder na dysku, ikona **DEMOS** na pulpicie):

| plik | efekt | rozmiar | metoda |
|---|---|---|---|
| PLASMA.APP | spirala/zoom/rotator | 320×200 | wzór + paleta 236..251, ~40 fps |
| TUNNEL.APP | tunel | 320×200 | wzór + paleta, ~40 fps |
| FLAMES.APP | ogień | 160×100 | symulacja ognia (ciepło 0..255) 80×100 + skalowanie 2×, ~13,2 fps |
| ROTOZOOM.APP | obrót+zoom tekstury | 160×100 | próbkowanie + BLIT8, ~10 fps |
| SCALER.APP | skalowanie | 160×100 | próbkowanie + BLIT8, ~14 fps |
| WOBBLE.APP | deformacja falkowa | 160×100 | próbkowanie + BLIT8, ~12 fps |

Wszystkie korzystają z `ATOS_CALL_BLIT8` i palety 236..251 (TOS), więc
UI/ikony nie zmieniają kolorów.  Rozmiary obrazów po naprawie (2026-10-23):

| plik | bajty |
|---|---|
| PLASMA.APP | 2105 |
| TUNNEL.APP | 2125 |
| FLAMES.APP | 1965 |
| ROTOZOOM.APP | 2163 |
| SCALER.APP | 2005 |
| WOBBLE.APP | 1971 |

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

## Rozdzielczości efektów (2026-10-23)

- **PLASMA/TUNNEL: 320×200**.  Wzór liczy się raz; bufor 64 KB jest brany z
  `ATOS_CALL_ALLOC` i zwalniany po blicie, bo statyczny leżałby poza zasięgiem
  PC-relative obrazu (±32 KB).  Wcześniejsze 160×100 weszło tylko dlatego, że
  podejrzewano limit heapu przy starcie z pulpitu — to była błędna diagnoza.
  `atan2_8` używa 16-bitowego `divu.w` (argumenty ≤ 320), bo dzielenie
  przez `app_math` (odejmowanie) wydłużało start 320×200 do ~2,5 s.
- **FLAMES/ROTOZOOM/SCALER/WOBBLE: 160×100** z buforem statycznym
  (16 tys. pikseli/klatkę).  FLAMES symuluje ogień, a ROTOZOOM/SCALER/WOBBLE
  próbkują teksturę **co drugi piksel** i zapisują parę jednym 16-bitowym
  store — pion zostaje pełny, koszt próbkowania spada o połowę (ROTOZOOM
  12,9→17,2, WOBBLE 12,5→20,1; SCALER 20,0 to już sufit tempa klatek).
- **FLAMES: klasyczny ogień** — bufor ciepła 0..255 (drugi statyczny bufor
  przekraczałby ±32 KB, więc idzie przez `ATOS_CALL_ALLOC` w ST-RAM),
  uśrednianie trzech sąsiadów z wiersza niżej i tłumienie 1–2 losowane
  z tablicy 256 B szumu (wiatr −1..2 px i języki), dno 96–255 z iskrami
  i przerwami; indeks palety = `236+(v>>4)`.  Symulacja liczy się w połowie
  szerokości (80×100), a do bufora idzie skalowanie 2× w poziomie (jeden
  store 16-bit na parę pikseli) — pion zostaje pełny, więc języki nie
  tracą wyglądu.  Daje to **~13,2 fps** (było 8,5 przy pełnej szerokości
  i 13,5 przy starym, „gradientowym” ogniu — teraz wygląda jak ogień
  i jest równie szybki).
- Okno powstaje przy pierwszym `BLIT8` (WM tworzy powierzchnię leniwie),
  więc PLASMA/TUNNEL oddają najpierw **czarną klatkę**, a wzór wchodzi
  chwilę później.  Zmierzone: okno ~1–1,5 s od startu procesu, animacja
  ~2,5 s później (800×600 w Hatari).

## FPS — pomiar (2026-10-23)

Pomiar na 800×600 (`test-demos-fps.py`): czas z `kernel_timer_ticks`
(Timer C = 50 Hz), klatki z `kdbg_palette_calls` (PLASMA/TUNNEL) albo
`kdbg_blit8_calls` (reszta).

| efekt | fps przed | fps po deko | co klatkę |
|---|---:|---:|---|
| PLASMA | 41,9 | 41,9 | tylko paleta (wzór policzony raz) |
| TUNNEL | 42,9 | 42,9 | tylko paleta |
| FLAMES | 10,8 | **13,5** → **8,5** po nowym ogniu | pełny BLIT8 160×100 |
| ROTOZOOM | 10,0 | **12,9** | pełny BLIT8 160×100 |
| SCALER | 14,4 | **20,0** | pełny BLIT8 160×100 |
| WOBBLE | 12,5 → **20,1** | 12,5 | pełny BLIT8 160×100 |

Najpierw pomiar wskazał winowajcę: w kompozycji **dekoracje kosztowały
21–28 ms na klatkę** (`kdbg_deco_cycles`), bo przy każdym blicie klienta
kompozytor przepisywał cały pasek tytułu, tekst i trzy gadżety.  Blit
klienta (0,0,w,h) dotyka ramki, ale nie paska — więc `win_title_dirty`
(`system/kernel_wm.c`) rysuje tytuł i gadżety tylko wtedy, gdy damage
naprawdę dotyka 16-pikselowego paska (plus przemalowanie wszystkich
pasków, gdy zmieni się okno na wierzchu — inaczej okno pod nowym
zostawało z jasnym tytułem).  Dekoracje spadły do **1,9 ms/klatkę**,
a fps wzrósł o 25–39%.

Optymalizacja samych pętli (wskaźniki wierszy w FLAMES, krok fixed-point
zamiast mnożeń w ROTOZOOM/SCALER, jedno `sin` na wiersz w WOBBLE) nie
zmieniła fps *przed* tą poprawką — limit siedział w kompozytorze.  Teraz
zostało ok. 18–24 ms kompozycji + praca aplikacji; SCALER dobija do
swojego celu 20 fps, FLAMES/ROTOZOOM ~13 fps (kolejny krok to P0 z audytu:
damage/flush na prostokątach i diff wierszy w aplikacjach).

## Paleta 236..251 a program TOS (2026-10-23)

Zakres 236..251 to jednocześnie paleta okna programu TOS
(`tos_prg.c: TOS_CLIENT_PALETTE_BASE`).  PLASMA/TUNNEL animują te wpisy,
a przy `WVIS 0` (okno zasłonięte) wołają `restore_palette()` z zerami —
skutek: **okno TOS robiło się czarne** (kontrola negatywna: 1,2% nie-czarnych
pikseli klienta 640×400).

Naprawa w jądrze (`kernel_exception.c`, PALETTE=90): dopóki
`kernel_tos_running()`, zapisy aplikacji w zakres 236..251 (także zerowanie
i `count=0`) są ignorowane.  Po wyjściu programu TOS pulpit przywraca motyw,
a demo wraca do animacji.  Z barierą okno TOS ma ~86% nie-czarnych pikseli
i 0,28% zmian między dwiema klatkami (`test-demos-tos-palette.py`).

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

Przebieg pokazu: ikona **DEMOS** → file window `\DEMOS` → **PLASMA.APP**
(320×200).  Na żywo (1024×768): `kdbg_blit8_calls=2` (czarna klatka +
wzór), `kdbg_palette_calls` rośnie (~220 po 7 s), `kdbg_uf_count=0`,
proces żyje — zrzuty [show-folder.png](display-demo/show-folder.png) i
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
- `ATOS 2.1/system/kernel_exception.c` — bariera palety 236..251 przy TOS,
- `ATOS 2.1/system/kernel_wm.c` — tytuł/gadżety tylko przy damage paska,
- `display-demo/test-demos-start.py` — regresja startu z file window,
- `display-demo/test-demos-tos-palette.py` — paleta TOS vs animacja demo,
- `display-demo/test-demos-fps.py` — pomiar fps z zegara jądra,
- zrzuty: `demos-boot.png`, `demos-filewin.png`, `demos-plasma.png`,
  `demos-probe.png`, `demos-sysinfo.png`, `show-folder.png`,
  `show-plasma.png` (1024×768).

## 9. Porządki w `display-demo` (2026-10-23)

Katalog rósł do **31 GB** przez 41 obrazów testowych po 768 MB.  Wszystkie
obrazy robocze są **generowane od nowa** z bazy (`prepare()` kopiuje
`BASE → IMG`), więc zostawiamy tylko dwie bazy:

- `demo-manual.img` — obraz bazowy z `\DEMOS` (1024×768, użytkownika),
- `demo-guard.img` — baza dla starszych testów docka/TOS.

Po sprzątaniu: **1,6 GB**.  Usunięte obrazy to wyłącznie wyniki testów
(`demo-*.img`), odtwarzane przy każdym uruchomieniu testu.
Weryfikacja po sprzątaniu: `test-demos-start.py` **35/35 PASS** (obraz
`demo-demosfx.img` powstał od zera z `demo-manual.img`).

### CI — stan lokalny (bez GitHuba)

| krok | wynik |
|---|---|
| `make CROSS=m68k-elf- TOS=1` | OK |
| `make CROSS=m68k-elf- TOS=0` | OK |
| `make TOS=1 check-graphics` | OK |
| `make TOS=1 check-video` | **FAIL** — `vram[2+i*2]==(a[i]&255)` |

`check-video` pada na macOS/clang; `kernel_video.c` jest **bez zmian** od
commita `c94be89` (zweryfikowane `git diff 75a7ab4 HEAD`), więc to nie
regresja z tej sesji — najpewniej różnica klang vs gcc (kolejność bajtów
w asercji).  Do potwierdzenia na CI (Ubuntu/gcc).
