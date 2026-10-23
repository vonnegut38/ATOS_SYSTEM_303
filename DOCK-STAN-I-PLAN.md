# DOCK (dolny pasek) — CO JEST, A CO MA BYĆ

Dokument przekazania dla kolejnej sesji. Stan po **kroku 3 + menu PPM**: 2026-10-21.
Punkt wyjścia: commit `c554dd4` (krok 2).
Powiązane punkty w `PRZEKAZANIE-2026-10-17.txt`: **10aw** (wymagania + projekt),
**10ax** (cache ikon 16 px), **10ay** (pasek w WM), **10az** (krok 3: skróty),
**10ba** (jasnoszary pasek, unikalne ikony, menu PPM).

---

## 1. CZEGO CHCE UŻYTKOWNIK (wymagania, dosłownie)

- Pasek **nie jest stałym elementem pulpitu** — ma być „przezroczysty"/overlay.
- **Zwinięty** do **ikony po lewej stronie** (dolnej).
- **Klik rozwija go w prawo**; można go zwinąć albo tak zostawić.
- Wysokość: **podobna do górnej belki systemu (16 px) lub do 50% większa (24 px)**.
- **Lewa część**: skróty do aplikacji — można **dodać skrót i uruchomić** aplikację.
- **Prawa część**: ikony **uruchomionych** aplikacji, z **małym kółkiem zębatym** na ikonie.
- **Najechanie bez klikania** → pokazuje się **nazwa aplikacji**.
- **Klik** → **przywrócenie okna na ekran / na pierwszy plan**.
- Dodatkowo: **ikonkę u góry (task/desk) usunąć**, bo pasek przejmuje jej rolę.

---

## 2. CO JEST ZROBIONE (działa, sprawdzone)

### 2.1 Ikony 16 px (fundament, `10ax`)

| element | gdzie | stan |
|---|---|---|
| sekcja 16 px w `ICONS.DAT` | `tools/mk_icons_color.py` — `SIZES=[16,32,48,64]` | ✓ plik 232 389 B (16=13 935, 32=38 321, 48=67 327, 64=112 242 B) |
| drugi cache w jądrze | `system/kernel_graphics.c`: `kgfx_icons_small_prepare(blob,size)`, `kgfx_icons_small_ready()`, `kgfx_icon_small_draw(x,y,id)` | ✓ **98 ikon** w pamięci (`kdbg_icon_small=98`) |
| testy hosta | `tests/test_icons_dat_v5.py` (4 sekcje, rozmiary 16/32/48/64) | ✓ zielone |

Mechanizm: dekodowanie sekcji 16 px **tym samym** loaderem, kopia tabeli do
`icon_small_table[]`, **przejęcie** buforów (`icon_small_alloc_*`), powrót do
rozmiaru głównego. Wywołane **raz**, w gałęzi sukcesu ładowania ikon w
`kernel_main.c`.

### 2.2 Pasek w WM (`10ay`, `system/kernel_wm.c`)

| element | szczegóły |
|---|---|
| stałe/stan | `#define DOCK_H 24`, `static uint8_t dock_open`; liczniki `kdbg_dock_click`, `kdbg_dock_open`, `kdbg_dock_draws` |
| geometria | `dock_geometry()`: `y = screen_h - 26`, `x = 8`; zwinięty `w = 24`, rozwinięty `w = screen_w - 16` |
| rysowanie | `dock_draw()`: tło **`DOCK_BG` = indeks 15 palety (`#AAAAAA`, jasny szary)** w 8bpp / `WM_PAPER` (mono), „hamburger" (3 kreski, czarne na szarym); po lewej skróty (krok 3), po prawej ikony uruchomionych aplikacji z zębatką (krok 4) |
| przełączanie | `dock_press()`/`dock_release()`: press zapamiętuje slot, akcja przy **puszczeniu** w tym samym slocie |
| kolejność kompozycji | **na samym końcu** `kernel_wm_frame_tick()` — po oknach, dekoracjach i menu, przed kursorem → pasek jest NAD nimi; rysowany **co klatkę** (pulpit przemalowuje tło i zmazywał pasek) |

**Zmierzone:** klik 1→2→3, `open` 1→0→1, ~22 rysunki/s; zrzuty
`display-demo/dd2.png` (rozwinięty), `display-demo/w-golden-boot.png` (zwinięty).

**Złoty zrzut — świadome zmiany:** pasek jest widoczny przy starcie (zwinięty),
więc wzorzec to teraz **`5c1e5546f36edd91147a84a4c943193f2ef294f669705c3d64a0e4d0443a3e08`**
(`display-demo/test-wall-custom.py`, `REF`) — pasek **jasnoszary**. Poprzednie:
`65e67b09…` (pasek niebieski) i `0e821ede…` (bez paska).

### 2.3 Skróty z `LAUNCH.CFG` w WM (krok 3, 2026-10-21)

| element | szczegóły |
|---|---|
| wczytywanie | `dock_shortcuts_load()` leniwie, **przy pierwszym otwarciu** paska: najpierw `\SYSTEM\DOCK.CFG` (własna lista paska), a gdy go nie ma — `\SYSTEM\LAUNCH.CFG` (zgodność z krokiem 3 i pulpitem) |
| parser | linie `ETYKIETA=ścieżka`, `;`/`#` = komentarz, `*…` (builtiny pulpitu) pomijane; max. 8 skrótów, etykieta ≤12 znaków |
| ikona | **katalog `dock_catalog[]`**: każdy znany program/gra ma własną, sensowną ikonę (COMMANDER→`ICON_NC`, SYSINFO→`ICON_INFORMACJE`, TASKMGR→`ICON_KONFIGURACJA`, PLASMA→`ICON_OBRAZ`, ARKANOID→`ICON_ARKANOID`, FLASHBACK→`ICON_PLATFORMOWE`, SYSTOS→`ICON_TOS_PRG`, MODPLAY→`ICON_MUZYKA`, PRE2→`ICON_GRY`…). Dla nieznanych ścieżek fallback wg rozszerzenia; **`|NN`** na końcu wartości nadpisuje ikonę numerem z `ICONS.DAT` |
| rysowanie | `kgfx_icon_small_draw()` w każdym slocie (16 px, y+4), podświetlenie slotu pod myszą; mono = mały glyph okna |
| klik | press zapamiętuje slot, **release w tym samym slocie** uruchamia: `kernel_spawn_user_async()` dla `.APP`, `kernel_tos_start_async()` dla `.PRG/.TOS` (async, żeby nie zablokować pętli jądra) |
| hover | etykieta nad paskiem (`dock_tip_show`), rysowana tylko przy zmianie slotu; stary prostokąt oddawany jako damage |
| liczniki | `kdbg_dock_slots`, `kdbg_dock_launch`, `kdbg_dock_rc`; menu: `kdbg_dock_menu`, `kdbg_dock_add`, `kdbg_dock_remove`, `kdbg_dock_save_rc` |
| fallback | brak `DOCK.CFG` i pusty `LAUNCH.CFG` → `dock_short_defaults()`: COMMANDER, SYSINFO, TASKMGR |

**Zmierzone (2026-10-21):** `kdbg_dock_slots=3` dla testowego configu
(COMMANDER + `*TERMINAL` pominięty + SYSINFO|24 + TASKMGR), ikony 50/24/40;
klik w slot 0 → `kdbg_dock_launch=1`, `kdbg_dock_rc=0`, okno AC.APP na ekranie;
hover rysuje i zmazuje „COMMANDER”. Zrzuty: `display-demo/dock3-open.png`,
`dock3-tip.png`, `dock3-launch.png`.

**Złoty zrzut:** `5c1e5546…` BAJT W BAJT (jasnoszary pasek; skróty wczytują się
dopiero po otwarciu, więc boot jest stabilny).

### 2.4 Menu kontekstowe paska (PPM, 2026-10-21)

> UI paska jest **po angielsku** (spójnie z resztą systemu: FILE, SETTINGS,
> RUN...). Lokalizacja (PL i inne języki) przyjdzie później — na razie nie
> dodajemy warstwy tłumaczeń do menu.

| element | szczegóły |
|---|---|
| otwarcie | **prawy przycisk** na pasku (zwiniętym lub otwartym) → popup nad paskiem; PPM na slocie daje dodatkowo „REMOVE: &lt;name&gt;” |
| pozycje | „REMOVE: &lt;name&gt;” (tylko slot), „ADD ITEM...” (katalog), „CLOSE”; w liście dodawania: przewijanie „MORE &gt;”/„&lt; BACK” i „CANCEL” |
| katalog | `dock_catalog[]` — 16 programów/gier; lista pokazuje tylko nieobecne na pasku, z ikonami |
| zapis | `\SYSTEM\DOCK.CFG` (własny plik paska; **`LAUNCH.CFG` pulpitu zostaje nietknięty**), po zapisie `kblock_cache_clear()` i natychmiastowy reload — pasek zmienia się od razu |
| modalność | przy otwartym menu `kernel_wm_dock_at()` zwraca 1 dla **każdego** punktu; router (`kernel_exception.c`, `dock_wm_capture`) zjada zdarzenie, więc klik poza menu tylko je zamyka i nie klika okna pod spodem |
| rysowanie | `dock_menu_paint()` — ramka `WM_INK`, biały spód, niebieski pasek tytułu, czarne napisy, podświetlenie wiersza `NC_BRIGHT`; 16 px ikony obok pozycji; rysowane po `dock_draw()`, pod kursorem |
| liczniki | `kdbg_dock_menu` (otwarcia), `kdbg_dock_add`/`kdbg_dock_remove`, `kdbg_dock_save_rc` (0 = zapis OK), `kdbg_dock_menu_draws` |
| test | `display-demo/test-dock-menu.py` — PPM, dodanie PRE2, usunięcie COMMANDER, zapis `DOCK.CFG`, brak menu pulpitu pod spodem |

**Zmierzone:** start 3 pozycje → DODAJ PRE2 = 4 (`add=1`, `save_rc=0`) →
USUN COMMANDER = 3 (`remove=1`, `save_rc=0`); `DOCK.CFG` po zakończeniu:
`SYSINFO|24`, `TASKMGR|40`, `PRE2|22`. Zrzuty: `display-demo/dockmenu-main.png`,
`dockmenu-add.png`, `dockmenu-added.png`, `dockmenu-removed.png`.

**Uwaga:** menu zmienia listę **docka** (`DOCK.CFG`), a nie ikony pulpitu
(`LAUNCH.CFG`). To świadome rozdzielenie — pulpit ma własne builtiny
`*TERMINAL`/`*TRASH`, których nie chcemy nadpisywać.

### 2.5 Znaczek `[>]` na lewym skrócie (krok 4, 2026-10-21)

Po uwadze użytkownika: naturalne miejsce znacznika „program działa” to **ikona
skrótu po lewej**, a nie osobny duplikat po prawej. Prawa strona została tylko
dla aplikacji **bez skrótu** (np. uruchomionych z pulpitu/shellu).

| element | szczegóły |
|---|---|
| lista | `dock_run_build()`: okna z `wm.win[]` **bieżącej sesji**; najpierw zminimalizowane (`flags&8`), potem widoczne (`flags&1`), od wierzchu Z; pomija tło pulpitu (`flags&4`), konsolę (pid 0) i pid pulpitu |
| dopasowanie | nazwa procesu 8.3 (`kernel_user_pid_name`) → `dock_short_for_name()` porównuje ją z bazą ścieżki skrótu. Trafienie: `dock_short_running[i]=1` i **znaczek na lewym skrócie**, bez duplikatu po prawej. Brak trafienia: pozycja na prawej (maks. 5). TOS async (`TOS_ASYNC_PID`) → pierwszy skrót `.PRG` + `ICON_TOS_PRG` |
| znaczek | `dock_badge_draw()`: 7×7 czarna plakietka z białą strzałką `>` (5×5) w prawym górnym rogu ikony — czytelnie `[>]`. Rysowany na lewym skrócie działającej aplikacji **i** na prawej ikonie bez skrótu. Przy zwiniętym pasku ta sama plakietka na hamburgerze, gdy **cokolwiek** jest zminimalizowane (`dock_hidden_any`) |
| klik w ikonę | `kernel_wm_activate_pid(pid)` — zdejmuje minimalizację / podnosi okno i daje fokus; **nie spawnuje** drugiej kopii |
| lewy skrót | `dock_launch()` najpierw `kernel_user_find_running_app(path,&session)`; gdy program już działa: przełącza sesję (jeśli inna) i `kernel_wm_activate_pid(pid)`. TOS: `kernel_tos_async_owns(TOS_ASYNC_PID)` + `kernel_wm_activate_pid(TOS_ASYNC_PID)` |
| liczniki | `kdbg_dock_left_running` (ile lewych skrótów ma `[>]`), `kdbg_dock_running` (ile pozycji tylko po prawej), `kdbg_dock_restore` (przywrócenia) |
| test | `display-demo/test-dock-running.py` |

**Zmierzone:** SYSINFO (ma lewy skrót) start → minimalizacja → `left_running=1`,
`right_running=0`; klik w lewy skrót → `launch` nadal 1, `restore=1`. PLASMA
(bez skrótu) uruchomiona hookiem testowym → minimalizacja → `right_running=1`,
`left_running=1`; klik w prawą ikonę → `restore=2`. Zwinięty pasek → `open=0`
i `[>]` na hamburgerze. Zrzuty: `display-demo/dockrun-left-badge.png`,
`dockrun-left-restored.png`, `dockrun-right-badge.png`,
`dockrun-right-restored.png`, `dockrun-closed.png`.

### 2.6 Górna belka bez ikon task/desk (krok 5, 2026-10-21)

- `task_draw()` **nie rysuje już** trójkąta listy okien ani podkreślenia;
  `desk_draw()` i `desk_glyph()` zostały **usunięte**.
- Zostaje **maszyneria dropdownów** (`task_click`, `desk_click`, rysowanie list
  w `task_draw`) wraz z hit-testem — na wypadek podpięcia pod inny skrót/menu.
  W praktyce obszar w prawym górnym rogu jest pusty (niewidoczny hotspot).
- Przełączanie desków: `Shift+Alt+F10` oraz menu sesji (prawy przycisk);
  numer desku nie jest już rysowany.
- Złoty zrzut: **`15424d43…`** (górna belka bez ikon).

### 2.7 Więcej niż 2 aplikacje — limit slotów procesów (2026-10-21)

**Objaw:** trzecia aplikacja z rzędu nie startowała; `kdbg_dock_rc` =
`0xFFFFFC6F` = **`-0x391`** (brak wolnego slotu w `process_table`).
Przy `USER_PROCESS_SLOTS=6` cztery sloty zajmują usługi startowe (`INIT.APP`,
`GFX.APP`, `GUI.APP`) i pulpit, więc dla aplikacji zostawały tylko **2**.

**Naprawa:** `USER_PROCESS_SLOTS=12` (4 + 6 okien WM + 2 zapasu na procesy
potomne). BSS rośnie o ~5,3 KB; nie zmienia zrzutu startowego.

**Test:** `display-demo/test-dock-multi.py` odpala z paska **5 aplikacji**
(COMMANDER, SYSINFO, TASKMGR, PLASMA, MODPLAY): każda `rc=0`, `launch=1..5`,
`left_running=5`; klik w SYSINFO podnosi jego okno (`restore=1`), a TASKMGR po
REFRESH pokazuje **wszystkie 5** (i 12 slotów). Zrzuty:
`display-demo/multi-5apps.png`, `multi-raise-sysinfo.png`, `multi-taskmgr.png`.

**TASKMGR.APP:** `SLOTS` 6→**12**, wiersz 16 px (12 wierszy w oknie 480×320),
lista rysowania 160; pętla zdarzeń nie gubi już odświeżania po komunikacie
(`m.sender=0` + brak `continue`).

### 2.8 GUI: 8 klientów i brak blokady usługi (2026-10-21)

**Objaw:** przy 3 aplikacjach okna są aktywne, ale nie reagują na mysz
(SYSINFO nie przełącza DISK/BENCHMARK/DEVICES); zamknięcie TASKMGR „zatyka”
i okno wraca.

**Przyczyna:** `GUI.APP` miał tablicę **4 klientów** (`applications: .space 16`).
Pulpit + 3 aplikacje = 4, więc czwarta aplikacja (np. TASKMGR otwarty przy
trzech) **nie rejestrowała się**, ale `GUI_BEGIN_KEYS` i tak ustawiał ją jako
`foreground_pid`. Dodatkowo `reply_send` przy `-0x3c2` (pełna skrzynka
klienta) zapętlał się bez końca i **blokował całą usługę GUI** — stąd aktywne
ramki i martwe aplikacje.

**Naprawa:** `applications` 4→**8** (32 B, pętle `#7`); `reply_send` przy
`-0x3c2` **odrzuca odpowiedź** i wraca do `service_loop` zamiast blokować
usługę.

**Test:** `display-demo/test-dock-input.py` — 4 aplikacje (SYSINFO, TASKMGR,
PLASMA, MODPLAY): SYSINFO przełącza DISK→BENCHMARK, TASKMGR zamyka się
przyciskiem X i **nie wraca**. Zrzuty: `input-1-*`, `input-4-*`,
`input-taskmgr-closed.png`.

### 2.9 Pełna skrzynka WMOV/KMOU blokowała odpowiedzi GFX (2026-10-21)

**Objaw na żywo:** po kilku oknach SYSINFO wybiera zakładkę (przycisk
wciśnięty), ale zawartość zostaje stara; TASKMGR nie reaguje na kliknięcia
procesów/KILL/SUSPEND; okna są „aktywne”, ale martwe.

**Przyczyna:** klient czeka na odpowiedź GFX/GUI, a jego skrzynka jest pełna
**WMOV/KMOU** (ruch okien/myszy). `user_message_send` evictował tylko KMOU;
gdy w skrzynce były WMOV, zwracał `-0x3c2`, a `GFX.APP` zapętlał się w
`reply_send` — wstrzymując rysowanie **wszystkich** okien. Próba zmiany
GFX.APP na „drop po 8 próbach” **popsuła boot** (utracona odpowiedź
krytyczna), więc GFX.APP wrócił do oryginału.

**Naprawa (jądro):** przy pełnej skrzynce najpierw podmieniany jest KMOU;
jeśli go nie ma — **najstarszy komunikat, który nie jest KEXI** (lifecycle).
Odpowiedź usługi zawsze dochodzi; ginie najwyżej WMOV/KMOU.

**Zweryfikowane na żywo (1024×768, 4 aplikacje):** SYSINFO DISK→DEVICES
przełącza treść (`live10-disk.png`, `live10-sysinfo4.png`). TASKMGR: lista
sama się odświeża (polling), wybór wiersza trzyma się po PID
(`live12-select.png`).

**TASKMGR.APP:** `receive(...,0)` + `pause_tick` — lista odświeża się bez
klikania; `sel_pid` zamiast indeksu, więc snapshot nie gubi zaznaczenia.
**21.10 (później):** pełny snapshot 12 slotów i pełny paint przy **2 Hz**
obciążały jednowątkową usługę GUI — przy TASKMGR + SYSINFO mysz zwalniała,
a taby nie reagowały. Najpierw 0,5 Hz, ale SYSINFO nadal zamierał po
przełączeniu na DISK. **Auto-refresh usunięty całkowicie**: lista odświeża
się tylko na **REFRESH/F1** i po akcjach; pętla nadal odbiera kliknięcia/
WCLS. Kompromis: nowe procesy pojawiają się na liście po REFRESH.

### 2.10 Audyt 21.10: receive/TASKMGR i priorytety IPC

**Potwierdzone i naprawione:**

1. **TASKMGR gubił zdarzenia jądra.** `receive()` zwraca **0 = sukces**,
   `<0 = brak wiadomości`; kod traktował 0 jako brak i dodatkowo filtrował
   `if(got&&m.sender)`, a zdarzenia jądra (WCLS/KMOU/KKEY) mają `sender==0`.
   Efekt: X nie kończył procesu, okno mogło wracać. Teraz:
   `if(receive(&m,0)==0)got=1; else pause_tick();` i `if(got){...}` bez
   filtra sender. Test `test-dock-input.py` sprawdza **zakończenie procesu**:
   po WCLS klik w slot paska musi dać `kdbg_dock_launch + 1` (PASS, 4→5).
2. **IPC nadpisywał ważne komunikaty.** Nasza ewikcja „najstarszy nie-KEXI”
   mogła zjeść WCLS/KKEY/klik/odpowiedź usługi. Nowa polityka: odpowiedź
   usługi mieści się już przy 6 komunikatach (input ma cap 6); ostatni slot
   (7) jest zarezerwowany na KEXI. Dopiero przy 7 evictowany jest **wyłącznie**
   WMOV albo KMOU z `buttons==0` (sam ruch); nigdy klik/klawisz/WCLS/odpowiedź.
3. **GUI nie gubi już odpowiedzi.** Usunięty „drop na -0x3c2”; usługa czeka
   (yield) na zwolnienie miejsca, a jądro gwarantuje slot. GFX.APP bez zmian
   (401 B); wspólna polityka IPC usuwa najczęstszą przyczynę `-0x3c2`.

**Testy:** `test-dock-input.py` (4 aplikacje, taby SYSINFO, WCLS + zakończenie
procesu) PASS; step3/menu/running/multi/golden PASS.

**Do zrobienia później (wydajność):** odmalowywać tylko zmienione wiersze,
ograniczyć odświeżanie zminimalizowanych okien. Pliki `outputs/...` z audytu
nie były obecne w workspace — analiza na podstawie źródeł.

### 2.11 Input cap 6→4: miejsce na odpowiedzi usług (2026-10-22)

**Objaw:** SYSINFO zamierał po DISK dopiero przy **ruchu myszy**; testy
wstrzykujące same kliknięcia przechodziły. Ruch zapełniał skrzynkę inputu do
6 komunikatów; odpowiedź GFX nie miała miejsca (`-0x3c2`), GFX.APP ponawiał
i blokował usługę — okna „aktywne”, aplikacje martwe, mysz zwalniała.

**Naprawa:** `USER_MAILBOX_INPUT_DEPTH` **6→4** — input nie zajmuje całej
skrzynki, więc odpowiedź usługi mieści się przy 4 (do 7 evict tylko
WMOV/motion). TASKMGR nie ma auto-refresh (10bj), więc nie dokłada ruchu.

**Test:** `test-dock-input.py` dodaje **20 zdarzeń ruchu** przed kliknięciem
DISK; potem DISK→BENCHMARK przełącza treść, WCLS kończy proces (`launch 4→5`).
Zrzuty `input-4-*`, `input-taskmgr-*`.

### 2.12 TASKMGR odświeża się na fokus (bez pollingu) — 2026-10-22

Auto-refresh usunięty (10bj) oznaczał, że nowe aplikacje nie pojawiały się na
liście. Zamiast pollingu WM wysyła teraz **`WFOC`** (`0x57464f43`) do
właściciela okna przy: `wm_raise`/restore/zoom/click-to-focus. TASKMGR na
`WFOC` robi `snapshot(); paint();`. Efekt: po kliknięciu/przywróceniu
TASKMGR lista pokazuje wszystkie uruchomione aplikacje, a w tle nie ma
żadnego odświeżania. Test: `input-taskmgr-top.png` — SYSINFO, TASKMGR,
PLASMA, MODPLAY na liście po fokusie.

### 2.13 CPU%: licznik per-tick w jądrze (2026-10-22)

`SYS_CPU` (70) zwracał `cpu_ticks` (preempcje), a TASKMGR liczył procent
między własnymi snapshotami — stąd 0% dla bezczynnych i przy rzadkich
snapshotach. Teraz jądro w `kernel_user_preempt_context` zlicza **każdy
tick timera** bieżącego procesu (`cpu_window`) i co 50 ticków (1 s) publikuje
`cpu_percent = window*2` (0..100). `SYS_CPU` zwraca ten procent, TASKMGR
wyświetla go bez własnej delty. Bezczynne aplikacje nadal 0% (poprawnie);
aktywne pokazują ostatnie okno 1 s.

### 2.14 KILL zamyka okno (2026-10-22)

`kernel_user_kill()` zwalniał pamięć i powierzchnie, ale **nie wołał
`kernel_wm_close_pid()`** — po KILL PLASMA proces znikał, a okno z ostatnią
zawartością zostawało. Dodane przed `ksurface_release_owner`; teraz KILL
usuwa okno tak samo jak normalne wyjście. (Uwaga: CPU% to nadal **per
proces**; bezczynny TASKMGR/SYSINFO = 0% jest poprawne.)

---

## 3. CZEGO BRAKUJE (do zrobienia)

**Zrobione** (było na tej liście): skróty z `LAUNCH.CFG`/`DOCK.CFG`, unikalne
ikony 16 px, klik uruchamiający, podpowiedź z nazwą, menu PPM z dodawaniem/
usuwaniem pozycji, prawa strona z aplikacjami bez skrótu, **`[>]` na lewych
skrótach**, **usunięte ikony task/desk u góry**.

1. **Kosmetyka** — ~~separator lewa/prawa~~ **ZROBIONE (2026-10-23)**:
   cienka czarna kreska (1 px) w przerwie między ostatnim skrótem a pierwszą
   ikoną uruchomionej aplikacji bez skrótu; rysowana tylko przy otwartym
   pasku i gdy jest miejsce (`rx > lx+3`), więc zrzut startowy (pasek
   zwinięty) się nie zmienia.  Zrzut: `dock-separator.png` (FLAMES bez
   skrótu → prawa strona, kreska przy x≈761, y=585).
   ~~menu PPM~~ **ZROBIONE (2026-10-23)**: PPM na prawej ikonie (aplikacja bez
   skrótu) otwiera menu `APPLICATION` → `MINIMIZE`, `CLOSE`, `CANCEL`.
   MINIMIZE woła `window_minimize()`, CLOSE — `kernel_wm_close_pid()`; liczniki
   `kdbg_dock_minimize`, `kdbg_dock_close`.  Test:
   `display-demo/test-dock-ppm.py` (FLAMES: minimize zatrzymuje animację,
   klik ikony przywraca, close kończy proces — `kdbg_end_pid` rośnie),
   zrzuty `dock-ppm-menu.png`, `dock-ppm-closed.png`.
   ~~prawa ikona blisko krawędzi~~ **ZROBIONE (2026-10-23)**: `DOCK_RIGHT_PAD`
   = 10 px (było 4) — ikona prawej grupy ma oddech od ramki paska; separator
   i hit-test PPM przesunięte razem z nią.  Zrzut: `dock-right-pad.png`.
   **DOCK: komplet** — zostały tylko pozycje z innych działów (P0 wydajność).
2. ~~**Ukryte hotspoty**~~ — **ZROBIONE (2026-10-23)**: klik w puste miejsce
   prawego górnego rogu nie otwiera już dropdownu task/desk; wywołania
   `task_click`/`desk_click` usunięte z gałęzi press (funkcje zostają
   w źródle, `__attribute__((unused))`).  Efekt uboczny: `--gc-sections`
   wyrzucił całą maszynerię list — `KERNEL.SYS` **234 616 → 232 640 B**.
   Test: `test-demos-start.py` 35/35 (kliknięcia w ikony/wiersze nadal
   działają) + kontrola, że klik w róg nie zmienia ekranu.

3. ~~**Kolor aktywnego paska**~~ — **ZROBIONE (2026-10-23)**:
   - aktywne okno = **najwyżej położone okno dekorowane** (`active_idx`), a nie
     „ostatni wpis w tablicy” (na końcu stoi niewidoczne okno konsoli/tła —
     dlatego żaden pasek nie był jaśniejszy),
   - kolory: **aktywny = wpis 18** (motyw CLASSIC podjaśniony `0x00c → 0x04f`,
     nadal niebieski, jaśniejszy), **nieaktywny = wpis 14** (`0x777`, szary),
   - przy zmianie okna na wierzchu paski trafiają do **damage** — chrom rysuje
     się tylko w obszarze damage (`deco_vis`), więc bez tego stary kolor
     zostawał (to był powód, dla którego dwie próby „na flagach” nie działały),
   - diagnostyka: `kdbg_active_idx`, `kdbg_wm_count`, `kdbg_title_fill[]`
     (indeks koloru paska per okno — po tym poznaje się, czy okno było
     przemalowane).
   Test: `display-demo/test-wm-title-colors.py` (PLASMA + FLAMES: pasek
   aktywny `(0,69,255)`, nieaktywny `(117,117,117)`), zrzut
   `wm-title-colors.png`; pełna regresja `test-demos-start.py` 35/35.

---

## 4. JAK DOROBIĆ (konkretny plan, z gotowymi mechanizmami)

### Krok 3 — sloty-sk r óty z LAUNCH.CFG — **ZROBIONE (2026-10-21)**

Całość po stronie **JĄDRA (WM)** — bez nowych opcodów i bez angażowania pulpitu.
Tak jak zalecał plan; poniżej stan faktyczny:

- Format `ETYKIETA=ścieżka` (parser jak w `desktop_wm.c:launch_load()`); `*` na
  początku wartości = builtin **pomijany** (nie ma czego spawnować). Czytanie:
  najpierw `\SYSTEM\DOCK.CFG` (własna lista paska), potem `\SYSTEM\LAUNCH.CFG`;
  **leniwie, przy pierwszym otwarciu** (`dock_shortcuts_load()`).
- Maks. 8 slotów; etykieta ≤12 znaków. Slot 24 px: ikona 16 px na `y+4`
  (`kgfx_icon_small_draw`), bez etykiety w slocie (etykieta = tooltip).
- Ikona: **katalog `dock_catalog[]`** (ścieżka→ikona) daje każdemu programowi
  i grze własną ikonę; dla nieznanych ścieżek fallback wg rozszerzenia.
  **`|NN`** na końcu wartości nadpisuje ikonę numerem z `ICONS.DAT`, np.
  `SYSINFO=…\SYSINFO.APP|24`. Ten sam katalog zasila listę „ADD ITEM...”.
- Klik: press zapamiętuje slot, **release w tym samym slocie** uruchamia.
  `.APP` → `kernel_spawn_user_async()`; `.PRG/.TOS/.TTP/.GTP` →
  `kernel_tos_start_async()` (wersja async; `kernel_tos_run_program()`
  zablokowałoby pętlę jądra razem z paskiem). W `TOS=0` `.PRG` zwraca `-0x2ff`.
- Hover: `dock_tip_show()` rysuje nazwę nad paskiem, **tylko przy zmianie
  slotu**; po zjechaniu stary prostokąt idzie jako `wm_damage_add()`, więc tło
  wraca. Podświetlenie slotu pod myszą (8bpp: `NC_BRIGHT`).
- Brak `DOCK.CFG` i pusty `LAUNCH.CFG` → 3 domyślne skróty (COMMANDER,
  SYSINFO, TASKMGR); `DOCK.CFG` z samym nagłówkiem = świadomie pusty pasek.

**Pułapka odkryta przy tym kroku:** sama zmiana `dock_open` **nic nie
przerysowuje**. `kernel_wm_frame_tick()` kończy się na
`if(!wm.damage_count){kvideo_flush();return;}`, a mysz nie generuje damage'u
WM. Dlatego `dock_release()` dodaje damage starego i nowego prostokąta paska +
`wm_force_compose=1`, a `dock_hover_poll()` (wołany co klatkę po
`cursor_sync()`) wymusza kompozycję, gdy zmieni się slot pod wskazaniem.
Bez tego pasek „otwierał się” tylko w licznikach (`open=1`), a na ekranie
zostawała zwinięta ikonka, a `dock_short` w ogóle się nie wczytywał.

**Uwaga:** mapowanie ścieżka→ikona jest teraz **wspólne** dla paska i menu
(`dock_catalog[]` w `kernel_wm.c`). Pulpit ma własne `ic_id_for()`/
`\SYSTEM\ICONS.CFG`; pasek nie czyta tej mapy, żeby nie dodawać I/O na starcie.

### Krok 3b — menu kontekstowe paska (PPM) — **ZROBIONE (2026-10-21)**

- PPM na pasku: `dock_right_click()` → `dock_menu_open_at()`. Na slocie menu ma
  „REMOVE: &lt;name&gt;”, zawsze „ADD ITEM...” (katalog) i „CLOSE”.
- PPM jest **modalne**: `kernel_wm_dock_at()` zwraca 1 dla każdego punktu, gdy
  menu jest otwarte, a router w `system/kernel_exception.c`
  (`dock_wm_capture`) zjada zdarzenie — menu pulpitu pod spodem się nie otwiera,
  a klik poza menu tylko je zamyka.
- „ADD ITEM...” listuje katalog bez pozycji już obecnych, 7 na stronę
  (`MORE >` / `< BACK` / `CANCEL`). Dodanie/Usunięcie zapisuje
  **`\SYSTEM\DOCK.CFG`** i natychmiast przeładowuje pasek
  (`dock_shortcuts_save/reload`). `LAUNCH.CFG` pulpitu zostaje nietknięty.
- Po zapisie `kblock_cache_clear()` — bez tego następny odczyt widzi stary plik
  (trap 7 z tej listy).
- Menu rysuje `dock_menu_paint()` po `dock_draw()`: ramka, biały spód, niebieski
  tytuł, czarne napisy, ikony 16 px przy pozycjach, podświetlenie wiersza pod
  myszą. Test: `display-demo/test-dock-menu.py`.

### Krok 4 — `[>]` na skrócie działającej aplikacji — **ZROBIONE (2026-10-21)**

Po uwadze użytkownika znacznik „program działa” trafił na **lewy skrót**;
prawa strona jest tylko dla aplikacji bez skrótu. Całość w jądrze, bez nowych
syscalli:

- lista z `wm.win[]`: okno ma pid właściciela (`window_owner_pid`), flagi
  widoczności/minimalizacji i tytuł; proces daje nazwę 8.3
  (`kernel_user_pid_name`, publiczny wrapper w `kernel_exception.c`), a nazwa
  — ikonę z `dock_catalog[]`.
- **dopasowanie**: `dock_short_for_name()` porównuje nazwę procesu z bazą
  ścieżki skrótu. Trafienie → `dock_short_running[i]=1` i `[>]` na lewym
  skrócie; **bez duplikatu po prawej**. Brak trafienia → pozycja na prawej
  (maks. 5, zminimalizowane najpierw). TOS async → pierwszy skrót `.PRG`.
- **przywrócenie**: `kernel_wm_activate_pid(pid)` — `window_restore` /
  `wm_raise` + fokus. **Nie ma drugiego spawnu.**
- **znaczek**: `dock_badge_draw()` — 7×7 czarna plakietka + biała strzałka
  `>`; przy zwiniętym pasku ta sama plakietka na hamburgerze, gdy **cokolwiek**
  jest zminimalizowane (`dock_hidden_any`).
- **lewy skrót też nie tworzy kopii**: `dock_launch()` pyta
  `kernel_user_find_running_app(path,&session)`, przełącza sesję gdy trzeba
  i przywraca okno. Dla `.PRG` sprawdzany jest
  `kernel_tos_async_owns(TOS_ASYNC_PID)`.
- hooki testowe: `kdbg_test_minimize=1` minimalizuje wierzchnie okno,
  `kdbg_test_spawn=1` uruchamia PLASMA (aplikację bez skrótu) na potrzeby
  testu prawej strony. W produkcji nikt ich nie ustawia.

### Krok 5 — usunięcie ikon u góry — **ZROBIONE (2026-10-21)**

- `task_draw()` **nie rysuje już** trójkąta listy okien ani podkreślenia
  (minimalizacja/lista nadal działa przez ukryty hit-test).
- `desk_draw()` i `desk_glyph()` **usunięte**; numer desku nie jest rysowany.
  Przełączanie desków zostaje na `Shift+Alt+F10` i w menu sesji (prawy
  przycisk). `desk_icon_rect`/`desk_click` zostają jako ukryty hotspot.
- `task_minimized_count()` usunięte (służyło tylko do podkreślenia ikony).
- Złoty zrzut: **`15424d43…`** (dwie próby identyczne).

---

## 5. PUŁAPKI Z TEJ SESJI (oszczędzą czas)

1. **Przełączanie na release, nie na press.** Sam „wiszący" press przy starcie
   przełączał pasek i złoty zrzut był niestabilny (`3319e208` vs `65e67b09`).
2. **Rysować pasek co klatkę.** Pulpit przemalowuje tło i zmazywał pasek;
   rysowanie „na brudno" zostawiało dziury. Przy zwiniętym to 24×24 px — tanio.
3. **Pasek musi rysować WM, nie pulpit.** Pulpit jest POD oknami.
4. **Aplikacje GUI nie są relokowane** — tablica `const char *const` trzyma
   adresy z linkowania i wskazuje w próżnię. Używać tablic znaków w linii
   (`char [N][M]`), jak `user_short_labels[3][12]`.
5. **Limit PC-relative (±32 KB)** dla GUI apps — każdy dodany kawałek tekstu
   może przesunąć dane poza zasięg (`relocation truncated to fit: R_68K_PC16`).
   Wtedy: usuwać martwy kod, nie zwiększać DBL_TICKS itp.
6. **FAT 8.3 = 8 znaków** — `DOCUMENTS`/`DOWNLOADS` (9) nie przechodzą.
7. **Po zapisach do FAT czyścić cache** (`kblock_cache_clear()`), inaczej
   kolejny odczyt widzi nieaktualne dane (to zepsuło listę ikon pulpitu).
8. **Złoty zrzut** (`test-wall-custom.py golden`) — aktualny REF:
   **`15424d43…`** (jasnoszary pasek, górna belka bez task/desk). Każda zmiana
   UI = świadoma aktualizacja REF.
9. **Zmiana stanu paska nie przerysowuje się sama.** `kernel_wm_frame_tick()`
   wychodzi przy `!wm.damage_count`; po `dock_release()` trzeba dodać damage
   (stary + nowy prostokąt) i `wm_force_compose=1`. Hover wymaga tego samego —
   dlatego `dock_hover_poll()` jest wołany co klatkę po `cursor_sync()`.
   Bez tego `kdbg_dock_open=1`, a ekran dalej pokazuje zwiniętą ikonkę.
10. **Klik w pasek nie może przelatywać do okna pod spodem.** `dock_press()`
    sprawdza cały prostokąt paska (`dock_inside()`), także puste miejsce;
    akcję wykonuje dopiero release w tym samym slocie co press.
11. **`.PRG` z paska idzie przez TOS async.** `kernel_tos_run_program()`
    blokuje pętlę jądra (a z nią rysowanie paska); używać
    `kernel_tos_start_async()` (tylko `CONFIG_TOS=1`).
12. **Pasek rysować po dekoracjach okien.** `dock_draw()` musi być na samym
    końcu kompozycji (po `overlay_blit()`); wcześniej stał przed pętlą
    dekoracji i dolna ramka/uchwyt okna zasłaniały pasek.
13. **PPM na pasku trzeba przechwycić w routerze.** Sam `dock_right_click()`
    w WM nie wystarczy: zdarzenie poleciałoby też do pulpitu i otworzyło jego
    menu pod spodem. `kernel_wm_dock_at()` + `dock_wm_capture` w
    `kernel_exception.c` zjadają cały gest; przy otwartym menu funkcja zwraca 1
    dla każdego punktu (modalność).
14. **Własny plik `DOCK.CFG`.** Zapisywanie `LAUNCH.CFG` z jądra gubiłoby
    builtiny pulpitu (`*TERMINAL`, `*TRASH`) i komentarze. Menu paska zapisuje
    `\SYSTEM\DOCK.CFG`, a pasek czyta go przed `LAUNCH.CFG`; po zapisie
    `kblock_cache_clear()` + natychmiastowy reload.
15. **Jedna mapa ikon.** `dock_catalog[]` (ścieżka→ikona) zasila i sloty, i
    listę „DODAJ”; bez tego każdy `.APP` dostawał ten sam `ICON_SYSTEM`
    i pasek wyglądał jak rząd identycznych zębów.
16. **Jedna żywa kopia programu.** Przed spawnem `dock_launch()` musi zapytać
    `kernel_user_find_running_app()` (a dla TOS `kernel_tos_async_owns()`);
    inaczej klik w lewy skrót uruchamia drugi proces, a nie przywraca okna.
    `kernel_wm_activate_pid()` robi restore/raise + fokus.
17. **Prawa lista: filtruj sesję i pid pulpitu.** Bez filtra
    `wm.win[].session` i `kernel_desktop_active_pid()` na pasku pojawiałoby się
    okno plików pulpitu i okna z innych desktopów.
18. **Najpierw dopasuj okno do lewego skrótu.** `dock_short_for_name()`
    porównuje nazwę procesu 8.3 z bazą ścieżki skrótu. Trafienie = `[>]` na
    lewym skrócie i **zero duplikatu po prawej**; dopiero reszta idzie na
    prawą. Bez tego użytkownik widzi dwie ikony tej samej aplikacji.
19. **Hooki testowe** (test-only): `kdbg_test_minimize=1` minimalizuje
    wierzchnie okno (test nie trafia w 15×13 gadżet), `kdbg_test_spawn=1`
    uruchamia PLASMA bez skrótu (test prawej strony). W produkcji nikt ich nie
    ustawia. Analogicznie `kdbg_test_mouse`.
20. **Górna belka bez ikon, ale z ukrytymi hotspotami.** `task_draw()` nie
    rysuje trójkąta ani glyphu, lecz `task_click()`/`desk_click()` nadal
    otwierają listy w pustym prawym górnym rogu. Jeśli mają zniknąć całkiem,
    usunąć też te funkcje (maszyneria listy może zostać). Nie malować tła pod
    ikonami — belkę rysuje pulpit; `task_draw` ma tylko dokładać dropdowny.
21. **`USER_PROCESS_SLOTS` to nie „ile aplikacji”.** Cztery sloty zjadają
    `INIT.APP`, `GFX.APP`, `GUI.APP` i pulpit. Przy 6 slotach trzecia aplikacja
    dostaje `-0x391` (brak slotu). Dla 6 okien WM potrzeba 4+6=10, dlatego
    jest 12. Objaw: `kdbg_dock_rc = 0xFFFFFC6F`; test `test-dock-multi.py`.
22. **GUI.APP ma własny limit klientów i jedną skrzynkę.** `applications[]`
    było 4 (pulpit + 3 aplikacje); czwarta aplikacja nie rejestrowała się, ale
    `GUI_BEGIN_KEYS` ustawiał ją jako foreground. `reply_send` przy `-0x3c2`
    (pełna skrzynka klienta) blokował **całą** usługę GUI — okna aktywne,
    aplikacje martwe. Teraz 8 klientów i odrzucenie odpowiedzi zamiast pętli;
    test `test-dock-input.py`.
23. **Pełna skrzynka klienta = martwe okna.** Klient czekający na odpowiedź
    GFX/GUI nie odbiera WMOV/KMOU; przy `-0x3c2` GFX/GUI blokują usługę.
    **Nie evictować** WCLS/KKEY/klików/odpowiedzi/KEXI. Jądro rezerwuje jeden
    slot (KEXI); odpowiedź mieści się przy 6, a przy 7 wolno evictować tylko
    WMOV albo KMOU z `buttons==0`. Próba „dropu” w GFX.APP psuła boot.
24. **`receive()`: 0 = sukces, <0 = brak wiadomości.** Nie pisać
    `if(!got){got=receive(...)}` — to odwraca wynik. Zdarzenia jądra
    (WCLS/KMOU/KKEY) mają `sender==0`; **nie filtrować** `if(m.sender)`.
    Inaczej X nie kończy procesu, a okno wraca. Test:
    `test-dock-input.py` sprawdza `kdbg_dock_launch + 1` po WCLS.
25. **Test zamykania musi sprawdzać proces, nie zrzut.** Sam brak okna nie
    dowodzi zakończenia; po WCLS klik w slot paska ma utworzyć nowy proces
    (launch+1). Hook `kdbg_test_close=1` zamyka wierzchnie okno tą samą
    ścieżką co X (window_close → WCLS).

---

## 6. JAK TESTOWAĆ

```bash
cd display-demo
python3 test-wall-custom.py golden          # zrzut startowy == 15424d43…
python3 test-icons-size.py boot48           # ikony 48 px, pomiar
python3 test-dock-step3.py                  # krok 3: DOCK.CFG/LAUNCH.CFG, ikony, hover, start
python3 test-dock-menu.py                   # PPM: DODAJ PRE2, USUN COMMANDER, DOCK.CFG
python3 test-dock-running.py                # krok 4: [>] na lewym skrócie, restore (nie spawn)
python3 test-dock-multi.py                  # 5 aplikacji naraz (limit slotów procesów)
python3 test-dock-input.py                  # 4 aplikacje: taby SYSINFO, zamknięcie TASKMGR
# pasek: klik w (20, 580) zwija/rozwija; PPM otwiera menu konfiguracji.
# Stan czytać z liczników jądra:
#   kdbg_dock_click, kdbg_dock_open, kdbg_dock_draws,
#   kdbg_dock_slots, kdbg_dock_launch, kdbg_dock_rc,
#   kdbg_dock_menu, kdbg_dock_add, kdbg_dock_remove, kdbg_dock_save_rc,
#   kdbg_dock_left_running, kdbg_dock_running, kdbg_dock_restore
```

`test-dock-step3.py` sprawdza też **pamięć jądra**: `dock_short` (etykiety,
ścieżki, ikony — m.in. `SYSINFO|24` i pominięty `*TERMINAL`), liczbę slotów
oraz to, że klik w puste miejsce paska nie przechodzi do okna pod spodem.
Zrzuty: `dock3-closed/open/tip/launch.png`.

`test-dock-menu.py` otwiera PPM na slocie, dodaje PRE2 z katalogu, usuwa
COMMANDER i po zamknięciu Hatari czyta `\SYSTEM\DOCK.CFG` z obrazu. Zrzuty:
`dockmenu-main/add/added/removed/empty.png`.

`test-dock-running.py`: SYSINFO ma lewy skrót — po minimalizacji dostaje
`[>]` (`kdbg_dock_left_running=1`, `kdbg_dock_running=0`), klik w lewy skrót
przywraca (`launch` nadal 1, `restore=1`). PLASMA nie ma skrótu — hook
`kdbg_test_spawn` uruchamia ją, po minimalizacji trafia na prawą
(`kdbg_dock_running=1`), klik w prawą ikonę przywraca (`restore=2`). Na końcu
`[>]` na zwiniętym hamburgerze. Zrzuty:
`dockrun-left-badge/left-restored/right-badge/right-restored/closed.png`.

Szybkie wstrzykiwanie myszy (7× szybsze niż stare): `Session.inject(x,y,btn)`
— jeden zapis do `kdbg_test_mouse` (patrz `10am`); `click_fast/dbl_fast` na
tym stoją. Klik w pasek działa od `y≈580` (prostokąt `y=574..598`);
PPM = `inject(x,y,2)` + `inject(x,y,0)`.

**CI:** `.github/workflows/ci.yml` buduje `TOS=1` i `TOS=0` + testy hosta;
po każdej zmianie sprawdzić oba joby.

---

## 7. PLIKI, KTÓRE TRZEBA ZNAĆ

| plik | rola |
|---|---|
| `system/kernel_wm.c` | kompozytor, górna belka (`task_draw`, `desk_draw`), **dolny pasek** (`dock_*`), **menu PPM** (`dock_menu_*`), okna |
| `system/kernel_graphics.c` | ikony: główny cache + **mały cache 16 px**, `kgfx_icon_small_draw` |
| `system/kernel_sessions.c` | mysz/klawiatura, mailbox testowy (`kdbg_test_mouse`), pump |
| `system/kernel_exception.c` | router myszy: `dock_wm_capture`; publiczne `kernel_user_pid_name()` i `kernel_user_find_running_app()` dla paska |
| `system/desktop_wm.c` | pulpit: ikony, okno plików (z kolumną boczną „My Atari"), `LAUNCH.CFG` |
| `system/kernel_main.c` | start jądra, ładowanie ICONS.DAT + przygotowanie cache 16 px |
| `display-demo/stress_atos.py` | harness: `Session`, `inject`, `click_fast`, `rd32`, `screen_text` |
| `display-demo/test-dock-step3.py` | test kroku 3: otwarcie, `dock_short`, ikony, hover, start z paska |
| `display-demo/test-dock-menu.py` | test PPM: dodaj/usuń, katalog, zapis `DOCK.CFG` |
| `display-demo/test-dock-running.py` | test kroku 4: `[>]` na lewym skrócie, prawa tylko dla aplikacji bez skrótu |
| `display-demo/test-dock-multi.py` | 5 aplikacji naraz: procesy, okna, podnoszenie skrótem |
| `display-demo/test-dock-input.py` | 4 aplikacje: przełączanie tabów SYSINFO, zamykanie TASKMGR |
| `PRZEKAZANIE-2026-10-17.txt` | pełna historia sesji, punkty 10aw–10bc |

---

## 8. DEFINICJA „GOTOWE" DLA DOCKA

- [x] pasek zwinięty = ikona po lewej; klik rozwija w prawo i zwija z powrotem,
- [x] lewa strona: ≥3 skróty z `DOCK.CFG`/`LAUNCH.CFG`, **unikalne ikony 16 px**,
      klik uruchamia, najechanie pokazuje nazwę (`test-dock-step3.py` zielony),
- [x] **PPM na pasku: menu „ADD ITEM...”/„REMOVE: ...”/„CLOSE”**,
      zapis do `DOCK.CFG` i natychmiastowe odświeżenie (`test-dock-menu.py` zielony),
- [x] **`[>]` na lewym skrócie działającej aplikacji** (widocznej lub
      zminimalizowanej), klik przywraca okno; aplikacje bez skrótu mają `[>]`
      po prawej; lewy skrót nigdy nie tworzy drugiej kopii
      (`test-dock-running.py` zielony),
- [x] ikony u góry (task/desk) usunięte; **dropdowny też (2026-10-23)** — brak ukrytego hit-testu,
- [x] **5 aplikacji naraz** (COMMANDER, SYSINFO, TASKMGR, PLASMA, MODPLAY):
      `rc=0`, `left_running=5`, podnoszenie skrótem działa
      (`test-dock-multi.py` zielony),
- [x] złoty zrzut stabilny w dwóch kolejnych bootach: **`15424d43…`** BAJT W BAJT
      (jasnoszary pasek, górna belka bez task/desk),
- [ ] CI zielone (TOS=1 i TOS=0) — lokalnie oba profile budują się i testy
      hosta przechodzą; workflow trzeba potwierdzić na GitHubie.
