# AtariSoft — testy programów TOS na ATOS (2026-10-24)

**Materiał:** `AtariSoft/` — 5 archiwów, 23 MB, rozpakowane do `AtariSoft/unpacked/`:

| program | typ | główny plik | zasoby |
|---|---|---|---|
| Stardust | gra (HDD, STE/Falcon, 2 MB) | `STARDUST/RUNME.TOS` | `FILES/`, `FSD273.HST`, `HAGA` |
| Papyrus X | procesor tekstu | `Papyrus X/papyrus.app` (1,5 MB) | `papyrus.rsc`, `papyrus.inf`, `Modules/` |
| Papillon 3.04 (DE) | DTP | `PAPILLON.PRG` | `PAPILLON.RSC`, `MODULE/`, `FONTS/` |
| PixArt 4.52 | edytor grafiki | `pixart.app` | `PIXART.RSC`, `ICON/`, `DOCS/` |
| Kobold 3.5 | menedżer plików | `KOBOLD35.PRG` | `KOBOLD_3.INF` |

## Metoda

Obraz roboczy (kopia `demo-manual.img`), program instalowany jako
`\SYSTEM\TEST\SYSINFO.PRG` (ścieżka ikony SYSTOS) + zasoby w tym samym
katalogu, odczyt liczników jądra: `kdbg_tos_faults`, `kdbg_tos_divzero`,
`kdbg_tos_compat_loads`, `kdbg_tos_adopted_module`,
`kdbg_tos_screen_fallbacks`.

## Wyniki

| program | efekt | liczniki |
|---|---|---|
| **SYSINFO.PRG** (kontrola) | ✅ pełne okno GEM (TOS 2.06/GEM 2.60/AES 3.30, mono 640×400) | — |
| **KOBOLD35.PRG** | ❌ „TOS STARTED”, ekran pusty | `compat_loads+1`, `adopted_module+1`, **`divzero+1`, `faults+1`** |
| **Papyrus X** | ❌ „TOS STARTED”, ekran pusty | bez faultów, bez fallbacków |
| PixArt, Papillon, Stardust | nietestowane w pełni — brak drzew katalogów (instalator nie tworzy katalogów) | — |

## Znalezione braki

1. **`\SYSTEM\TOS.SYS` nie było w obrazie** — warstwa zgodności TOS w ogóle się
   nie ładowała, każde uruchomienie TOS-owego programu kończyło się fallbackiem
   (`kdbg_tos_screen_fallbacks`).  Po wgraniu modułu (`build/system/TOS.SYS`,
   264 B) `compat_loads` i `adopted_module` rosną, fallbacki znikają.
   **Moduł został wgrany do `demo-manual.img`.**
2. **Kobold dzieli przez zero** po starcie (`divzero+1`, `faults+1`) — dzieli
   jakąś wartość z VDI/GEM, którą warstwa ATOS zwraca jako 0 (typowy kandydat:
   atrybuty tekstu / wymiary komórki / liczba kolorów).  Do znalezienia
   debugerem (który opcode VDI poprzedza dzielenie).
3. **Papyrus nie startuje bez faultów** — najpewniej brak `Modules/`
   (instalator obrazu nie tworzy katalogów) albo czeka na zdarzenie.
4. **Instalator AHDI nie tworzy katalogów** — blokuje PixArt/Papyrus/Papillon/
   Stardust, które potrzebują swoich drzew.

## Postęp (2026-10-24, ciąg dalszy)

- **`\SYSTEM\TOS.SYS` wgrany do `demo-manual.img`** — warstwa zgodności TOS
  ładuje się (`kdbg_tos_compat_loads`/`adopted_module` rosną, fallbacki znikają).
- **Nowe narzędzie `ATOS 2.1/tools/install_tree.py`** — kopiuje CAŁE drzewa
  katalogów do obrazu AHDI (tworzy katalogi wielopoziomowe, wpisy "."/"..",
  8.3).  Test: drzewo Papyrusa (70 plików, m.in. `Modules/`) wgrane do
  `\SYSTEM\TEST`.
- **Kobold 3.5**: po wgraniu modułu TOS nadal `divzero+1` i `faults+1` —
  dzieli przez wartość, którą warstwa ATOS zwraca jako 0.
- **Papyrus X**: z pełnym drzewem ładuje się BEZ faultów i bez fallbacków, ale
  nie prezentuje ekranu (25 s czekania) — trzeba prześledzić, na czym staje
  (VDI/GEMDOS), albo wymaga kolorowego ekranu.

## Znaleziony limit loadera (2026-10-24) — NAPRAWIONY

`kernel_tos_run_program()` odrzucał programy, których **tekst/dane/bss
przekraczały 0x70000 (448 kB)**, kodem `-6` — po cichu, a pulpit i tak
pokazywał „TOS STARTED”.  Dlatego **Papyrus X (1,5 MB) i PixArt (716 kB)
nigdy się nie ładowały**, a Kobold (192 kB) ładował się i padał dalej
(`divzero`).

Po podniesieniu limitu do 0x300000 (realnym ograniczeniem jest TPA 4 MB,
sprawdzane niżej): Papyrus zaczyna się ładować i wykonuje kod
(`kdbg_tos_faults +1` — wpada na błąd w swojej inicjalizacji, ale to już
inny, późniejszy problem).

## Trace Papyrusa (2026-10-24)

Po pełnym drzewie (`Modules/`) Papyrus ładuje się czysto, ale po 8 s:

```
tos_vdi_opcount  = tylko opcode 3 (1 raz)
tos_call_log     = PUSTE  (zero wywołań GEMDOS)
tos_aes_opcount  = PUSTE  (zero wywołań AES)
kdbg_tos_faults  = 0
```

Czyli program **nie wykonuje żadnego I/O plikowego ani AES** — stanął bardzo
wcześnie, przed otwarciem własnych zasobów, i nie zgłasza błędu.  To nie jest
problem braku plików (te są) ani fault CPU.

Do ustalenia: czy kod programu w ogóle wystartował (debug: PC wejścia i
`tos_last_caller_pc`) oraz czym się blokuje.  W warstwie jest już gotowy
kanał `tos_trace_gemdos` (opt-in przez debugger), ale jego wyjście idzie na
konsolę BIOS-u.

## Kobold — divzero zlokalizowany (2026-10-24)

Fault PC = `0x0401ACEE` (kod programu).  Disasemblacja (text od `0x04000440`):

```
401ace8:  divsw 0x0002df02,%d1     <- dzielenie przez slowo spod 0x2DF02
401acee:  mulsw 0x0002df02,%d1     <- tu zapisany PC faultu
```

Program trzyma pod `0x2DF00/0x2DF02/0x2DF08` swoje metryki (najpewniej
szerokosc/wysokosc komorki fontu) i **dzieli przez 0**.  Wartosci te pochodza
z VDI; w przebiegu program wywolal opcody **3, 43, 47, 65, 79, 201, 205,
213, 215, 227, 233** — czyli zestaw poza standardowym zakresem zaimplementowanym
w `tos_vdi.h` (do ~133).  `kdbg_vdi_dbginfo` (wynik vqt_fontinfo) zaczyna sie od
**0** — zgodne z hipoteza, ze nieznane opcody zwracaja zera.

**Wniosek**: brakuje obslugi czesci zapytan VDI, ktorych uzywa Kobold
(opcody 201–233); dostaje zera i dzieli przez nie.

**Korekta po odczycie `tos_aes_log` (2026-10-24)**: ostatnie 123 wywolania to
**AES 114 (`rsrc_obfix`)** — program iteruje po obiektach swojej Resources
i przelicza wspolrzedne znakowe na pikselowe.  Warstwa AES w ATOS jest
z założenia **stubem** ("LEGACY / EXPERIMENTAL"), wiec metryki, ktore z tego
wychodza, sa zerowe → `divsw` przez 0.  To nie jest pojedynczy brakujacy
opcode, tylko brak realnego AES (wind_*, rsrc_*, objc_*, form_*).

## Watchpoint / breakpoint na div (2026-10-24)

Proba zatrzymania w miejscu `divsw 0x2df02` (`0x0401ACE8`):

- `hatari-debug b 0x0401ace8` → **blad parsera** („condition comparison
  missing") — ten build debuggera nie przyjmuje breakpointu w tej skladni,
- `history 120` → „No history items to show" (CPU history nieaktywne),
- zrzut `m 0x2df00 16` (w chwili probej, bez zatrzymania):
  `b0 aa | 00 08 | 66 00 | 00 88 ...` — czyli `0x2DF02 = 0x0008` w tej próbce,
  wiec zero pojawia sie pozniej (program nadpisuje te metryki).

Do nastepnej proby: skladnia breakpointu (`help b` / `breaked`?) albo watchpoint
na zapis; ewentualnie sledzenie w warstwie AES (ktory opcode ustawia metryki
programu na 0).

## vst_point (VDI 107) — PRZEŁOM (2026-10-25)

Zgodnie z analizą (`ANALIZA-TOS-20261025.md`) brakowało `case VDI_VST_POINT`:
`ptsout` zostawało zerowe, Kobold dzielił przez wysokość komórki.

Dodane:
- `vst_point` (107): `ptsout = 8,13,8,16` dla 10 pt (8,6,8,8 dla mniejszych),
  `contrl[2]=2`, `contrl[4]=1`,
- `vst_height`: te same metryki znaku (13/6) i liczby słów wyjściowych,
- `v_opnvwk`: wypełnione `ptsout` metrykami ST-High (0/6, 0/13, 1/0, 40/0,
  15/11, 120/88) oraz `intout[39]=2`,
- AES: `appl_find` (13 → -1), `appl_read` (12 → 0 bez blokowania),
  `appl_getinfo` (130 → 5 zer, ale wypełnione), `wind_calc` (108 → ramka
  1 px + tytuł 18 px).

**Wynik dla Kobolda 3.5:**

```
przed:  divzero=1  faults=1  pc=0x0401ACEE  (divs $2DF02 = 0)
po:     divzero=0  faults=0  unsup=4
```

Kobold **nie pada** — otwiera okno WM (`SYSINFO.PRG`, klient 640×400) i żyje.
Nie rysuje jeszcze zawartości: czeka na komunikat WM_REDRAW, którego warstwa
AES nie dostarcza (`evnt_mesag` nie ma kolejki komunikatów).

Pozostałe „unsupported” po zmianie: AES 13/130/12/108 już obsłużone; zostały
3 dziwne wywołania GEMDOS (fn 281/309/338 — najpewniej błędny odczyt numeru
funkcji ze stosu) i jedno z warstwy 5 (fn 113).

### Kobold RYSUJE (2026-10-25) — WM_REDRAW z uchwytem okna

Kluczowa poprawka: `wind_open` wysyła `WM_REDRAW` **z uchwytem okna, które
program otworzył** (`msgbuf[1]=handle`).  Wcześniej `tos_msg_redraw()` wstawiał
uchwyt 0 — program filtrował taki komunikat jako obcy i ignorował, więc mimo
pętli zdarzeń nigdy nie malował.

Efekt: Kobold rysuje swój interfejs (dwa panele, box z „FREE/USED", kolumny),
`faults=0`, `evmes=2`.  Tekst jest CZYTELNY, ale linie nachodzą na siebie: zoom pokazuje
„FREE: 312 KBYTE" i „USED: 0 KBYTE" z pionowym przeplotem — program liczy
odstęp linii z metryki fontu (vst_point/vqt_attributes), a warstwa rysuje
glify 8x16 w innym rytmie.  To następny temat: spójne metryki fontu.

Dodane też: pierścień `tos_aes_log` 64→256 wpisów, liczniki
`kdbg_aes_last`/`kdbg_aes_last_pc`.

### Gdzie Kobold staje teraz (2026-10-25)

Po naprawie `vst_point` program **żyje**: okno WM jest, pętla zdarzeń chodzi
(`tos_evmulti_n=28`), dostał 1 komunikat (`tos_evmes_n=1`), zero faultów.
Nie maluje zawartości.  Histogram AES pokazuje rodzinę opcodów spoza
zaimplementowanych:

```
51 form_dial x28, 229 x52, 155 x2, 157 x3, 201, 203, 209 x2, 211, 215 x4, 217
```

Ostatnie wywołania w logu: `rsrc_obfix` (114) → VDI 129 → `graf_mouse` (78),
czyli program wszedł w pętlę zdarzeń, ale nie dostał/nie wykorzystał redrawu
do narysowania.  Następny krok: rozpoznać opcody 155–229 (rodzina form_/graf_/
menu_) i dostarczyć WM_REDRAW po `wind_open` (kolejka istnieje, wpis w logu
pokazuje 1 komunikat).

## Etap 0 (2026-10-25): „żadnych cichych zer" + diagnostyka TT-RAM

1. `tos_ptr_plausible()` akceptuje teraz zakres TPA (0x04000000–0x05000000),
   nie tylko < 0xC00000; to samo w odczycie opcode'u przy faultcie.  Efekt:
   **Pterm czyta kod wyjścia** (wcześniej zawsze 0), a diagnostyka widzi
   pamięć programu.
2. Nieobsłużony BIOS zwraca **-32 (EINVFN)** zamiast cichego 0.
3. Nieobsłużony VDI **wypełnia zadeklarowane wyjście** (`intout` wg
   `contrl[2]`, `ptsout` wg `contrl[4]`) zerami, zamiast zostawiać śmieci.

**Wynik dla Papyrusa (po poprawkach):**

```
faults 1, divzero 0
kernel_linef_pc = 0x041254DE      <- pierwszy raz WIDOCZNY (TT-RAM)
kernel_linef_op = 0x4A18          <- tst.b (a0)+  (dostęp do złego/nieparzystego wskaźnika)
```

Czyli Papyrus nie „skacze pod 0" — **wykonuje kod i pada na odczycie przez
wskaźnik** (najpewniej nieparzysty albo spoza przestrzeni programu).
**Rozwiązane (2026-10-25)**: `kernel_fault_a0 = 0`, a pod PC jest pętla
`tst.b (a0)+` — to **`strlen(NULL)`**.  Program Papyrusa wykonał:

```
41254dc: moveal %a0,%a1
41254de: tstb  %a0@+      <- A0 = 0, fault
...
41254fe: movel %a0,%d0
```

Czyli Papyrus **dostał NULL tam, gdzie spodziewał się wskaźnika na napis**
i oddał go do `strlen`.  Kolejny krok: znaleźć adres powrotu na stosie
(USP bywa raportowane jako 0 — `kernel_fault_usp` wymaga poprawki) i ustalić,
które wywołanie TOS zwróciło 0 zamiast wskaźnika (kandydaci: `shel_find`,
DTA/`Fsetdta`, pola basepage, `Setexc`).  Kobold po tych zmianach nadal
działa (faults 0, divzero 0).

## Etap 0.3 — stos przy faultcie (2026-10-25)

Stub `tos_fault_stub` zapisuje teraz `kernel_fault_sp` = %sp tuż przy wejściu
(przed ramką wyjątku).  Programy TOS chodzą w trybie nadzorcy, więc `%usp`
jest bezużyteczne do odtworzenia łańcucha wywołań.

Obserwacje (Papyrus): w jednym przebiegu `sp=0x4178764`, `a0=0`,
`pc=0x41254DE`; w następnym wszystkie zera — **odczyt stanu jest
niedeterministyczny** (prawdopodobnie łapany przed/po faultcie albo po
restarcie programu).  Do poprawy: zapisywać stan tylko przy PIERWSZYM
faultcie i odczytywać po ustabilizowaniu (np. po 2 s od faultu).

Wniosek o Papyrusie: `tst.b (a0)+` przy A0=0 to odczyt spod adresu 0 —
strona zerowa jest w ATOS niedostępna dla gościa, więc NULL kończy program.
Papyrus dostał NULL tam, gdzie spodziewał się napisu; źródło do ustalenia
z adresu powrotu na stosie (`kernel_fault_sp`).

## Papyrus — źródło NULL znalezione (2026-10-25)

Zrzut stosu przy faultcie (`kdbg_tos_fault_stack`, deterministyczny zapis)
pokazał ramkę wyjątku (SR=0x2500, PC=0x041254DE) i **adres powrotu
0x0410F360**.  Disasemblacja tego miejsca:

```
410f34e: jsr   0x10EF7E          ; helper (indeks 8)
410f354: tstw  %d0
410f356: beqs  0x410F366
410f358: moveal %a2@,%a0         ; A0 = *(a2)  <- NULL!
410f35a: jsr   0x12509C          ; strlen (0x041254DC)
410f360: addqw #1,%d0
410f362: movew %d0,%a2@(24)
...
410f374: moveal %a2@(4),%a0      ; kolejny napis (a2+4)
410f378: jsr   0x12509C
```

Czyli Papyrus **iteruje po tablicy wskaźników na napisy** w strukturze `a2`
(pola 0, 4, 8, ...) i liczy ich długości; **pierwszy wskaźnik jest NULL**.
`a2` leży w danych/BSS programu, a helper `0x10EF7E` decyduje, czy dany napis
jest brany — czyli NULL pochodzi z niezainicjowanego pola struktury.

Do ustalenia: co to za struktura i czym helper `0x10EF7E` miał ją wypełnić
(wywołania TOS: `shel_envrn`/`Dgetpath`/basepage albo plik konfiguracyjny).

## Helper 0x10EF7E — co robi (2026-10-25)

Disasemblacja pokazuje **tablicę dispatchu po indeksie**: dla kolejnych
wartości (8, 9, 10, …) bierze z `a4@` wskaźnik na strukturę, wybiera jej pole
(0, 4, 8, 12, 16), woła `jsr 0x10EC2C` i zwraca wynik w `a2`:

```
410ef8c: moveal %a4@,%a0
410ef8e: movel  %a0@(4),%d1
410ef92: movew  %d4,%d0
410ef94: jsr    0x10EC2C
410ef9a: moveal %a0,%a2
```

Czyli łańcuch jest: `a4` → pole struktury → `0x10EC2C` → napis → `strlen`.
NULL jest **jednym z pól struktury `a4`**.  Dalsze kroki (statycznie):
ustalić, co to za struktura i skąd `a4` (RSC programu? konfiguracja? wynik
wywołania TOS) oraz co robi `0x10EC2C`.

## Etap 0.4 — _vbclock / _frclock (2026-10-25)

`tos_clock_tick()` aktualizuje teraz oprócz `_hz_200` (0x4BA) także
**`_vbclock` (0x462)** i **`_frclock` (0x466)** = `ticks/4` (Timer C 200 Hz
→ 50 Hz VBL).  Weryfikacja w Hatari: po ~2 s od startu programu
`0x462 = 0x002EB518`, `0x466` = ta sama wartość (wcześniej zawsze 0).

Uwaga: **skala `_hz_200` wygląda na zawyżoną** (0x00BAD120 po ~2 min pracy,
czyli ~17 h) — wzór `tos_mfp_ticks += (now-last)*4` wymaga sprawdzenia;
programy mierzą delty, więc na razie nie blokuje, ale do poprawy.

**Kolejka VBL: ZROBIONA (2026-10-25).** `tos_clock_tick()` przy każdym
4. ticku (50 Hz) czyta `_vblqueue` (0x456) i woła handlery przez
`asf_tos_supexec` (tryb nadzorcy, d3=0), z limitem 8 wpisów i sprawdzaniem
zakresu adresów.  `etv_timer` (0x400) jeszcze nie jest wołany.

Weryfikacja: Kobold po włączeniu kolejki działa bez zmian (faults 0,
divzero 0, UI narysowane).

## Etap 0.5 — prgflags wykrywane (2026-10-25)

`kernel_tos_run_program()` czyta teraz `ph_prgflags` (offset +22 nagłówka):
`kdbg_tos_prgflags` = wartość, a programy bez bitu 1 (`PF_TTRAMLOAD`)
zwiększają licznik `kdbg_tos_tt_unsafe`.

Weryfikacja:

```
Kobold/Papyrus/prgflags = 0x7   (TT-RAM dozwolony)
Stardust RUNME.TOS      = 0x0   -> kdbg_tos_tt_unsafe = 1   (wykryty!)
```

Sam **TPA w ST-RAM** dla takich programów to osobny krok: wymaga dynamicznej
bazy TPA (dziś na sztywno 0x04000000) i osobnej puli ST-RAM.  Stardust
i tak potrzebuje jeszcze kolorowego ekranu.

## Następne kroki

1. Instalator drzew katalogów do obrazu (tworzenie katalogów + pliki),
2. Zbadanie `divzero` w Koboldzie (trace VDI/GEMDOS),
3. Kolorowa stacja VDI w warstwie TOS (ST-LOW 320×200×4 / STE) — bez tego
   kolorowe aplikacje zostaną na mono 640×400.

## Etap 0.4 dokończony — etv_timer + kolejka VBL z Timer C (2026-10-25)

Cztery usterki w jednym miejscu (`tos_clock_tick`):

1. **Zakres adresów ST-only.** Wskaźnik `_vblqueue` (0x456) i adresy handlerów
   musiały być `< 0xC00000`. Program TOS żyje w TPA (0x04000000+), więc
   **cała jego kolejka była odrzucana**, mimo że „kolejka działa".
   Nowy `tos_code_plausible()` = ST-RAM **lub** TPA; użyty do wskaźnika kolejki
   i do handlerów.
2. **Callbacki liczone „na wywołanie", nie „na tick".** `tos_clock_tick()` jest
   wołany i z ISR (50 Hz), i z każdego trapu sondującego — więc pętla programu
   dostawała wiele wywołań VBL na jeden VBL. Teraz liczy się `ticks` = przyrost
   `kernel_timer_ticks`; callbacki chodzą tylko gdy `ticks != 0`.
3. **`etv_timer` (wektor 0x100 = adres 0x400) nie był wołany wcale.** Setexc
   zapisywał wektor, ale nikt go nie wywoływał. Teraz: 4 wywołania na tick
   (200 Hz), bo tick Timer C to 1/50 s = 4 jednostki `_hz_200`.
4. **Zapis rejestrów przy wywołaniu z przerwania.** `asf_tos_supexec` zachowuje
   tylko zbiór callee-saved (d2–d7/a2–a6) — poprawne z trapu, ale przerwanie
   może trafić program w dowolnym miejscu i zgubić d0/d1/a0/a1. Nowy
   `asf_tos_call_guest` (tos_entry.S) zapisuje **wszystkie** rejestry i chodzi
   na IPL 6, żeby wolny handler zgubił ticki, a nie zagnieździł Timer C.

Dodatkowo hooki programu są czyszczone na starcie każdego uruchomienia
(`0x456 = 0`, `0x400 = asf_tos_default_etv`), bo oba są zwykłymi sysvarami i
przeżywają koniec programu — drugi przebieg wołałby kod z uwolnionego TPA.

**Test:** `system/tostick.c` → `TOSTICK.PRG`, scenariusz
`atos2-tools/scenario_tostick.py`. Program instaluje oba hooki **we własnym
tekście** (dowód: `handler=0x04000450` w TPA), czeka 400 jednostek `_hz_200`
i publikuje liczniki pod 0x860. Wynik w Hatari (TOS=1, `work/atos-v10-clean.img`):

```
etv=400  vbl=100  elapsed=400  ratio=4.00  done=0x900D
PASS: run happened / handler in TPA / _hz_200 elapses / etv ~200 Hz / VBL ~50 Hz
```

Regresja: `scenario_tos_accept.py` → **PASS** (TOSPROBE „ALL PASS", TOSCOL
markers), czyli ścieżka trapów i drugie uruchomienie bez zmian.

## `_hz_200` — raport „17 h po 2 min" NIE potwierdzony (2026-10-25)

Pomiar w maszynie: 400 jednostek `_hz_200` (nominalnie 2 s) trwa ~4–5 s czasu
emulacji (7,25 s ściennych z narzutem pętli sondy; emulacja 32 MHz z włączoną
konwersją do zrzutów chodzi poniżej czasu rzeczywistego). Skala jest
proporcjonalna do ticków — brak dowodu na zawyżenie z raportu. Do zamknięcia
tematu potrzebny pomiar na sprzęcie (TF536), nie w Hatari.

## Build — dwie naprawy przy okazji (2026-10-25)

- `demo_%.o` było plikiem pośrednim, więc make **kasował** je po linku; przy
  `-j` dwa cele sięgały po ten sam obiekt i jedno `rm` wywalało drugie
  (`ld: cannot find build/system/demo_WOBBLE.o: Invalid argument`). Dodane
  `.PRECIOUS: build/system/demo_%.o` — `make TOS=1 all` kończy się kodem 0.
- `image-v10-clean` przerywał się na `ICONS.DAT` („not a recognized Atari
  System image") — instalacja wymaga `--data`.

## Etap 0.6 — Mshrink oddaje TPA, linia poleceń w formacie Pascala (2026-10-25)

Dwie zmiany w warstwie, obie potrzebne, żeby zadziałał **launcher → program**
(czyli to, co robi każdy instalator, overlay i większość programów GEM):

1. **`Mshrink` naprawdę zwalnia ogon TPA.** Wcześniej tylko obniżał
   `tos_process_limit`; `tos_tpa_next` zostawał na szczycie, więc dziecko
   dostawało zero bajtów i `Pexec` kończył się kodem −6 („TOS STARTED", nic na
   ekranie). Teraz zapisuje też `p_hitpa` (basepage+4) i cofa `tos_tpa_next`.
2. **Linia poleceń `Pexec` to string PASCAL-a** (bajt długości + tekst), a nie
   C-string. Wcześniej bajt długości trafiał do argumentów, a czytanie szło za
   koniec bufora — to samo źródło, z którego w starych logach brały się
   „GEMDOS fn 281/309/338". Teraz: tail z `Pexec` jest kopiowany **dosłownie**
   do basepage dziecka (jak w TOS/EmuTOS `init_pd_fields`), a program
   uruchomiony natywnie (shell/pulpit) dostaje formę `" <argumenty>"` z
   długością obejmującą tę spację; bez argumentów długość 0.

Nowe programy testowe: `system/tostask.c` (rodzic: przenosi stos do własnego
BSS, `Mshrink` do 32 KB, `Pexec` dziecka), `system/tostask_stack.S` (przełączenie
stosu — w C się nie da, bo lokalne są liczone od SP), `system/tosarg.c`
(dziecko: publikuje swój `p_cmdlin` i kończy `Pterm(7)`).
Scenariusz: `atos2-tools/scenario_tostask.py`.

**Dowód (jeden przebieg, w którym maszyna nie wpadła w znany hang):**

```
0x8B0 = 5441534B  ("TASK")   0x8B4 = 0   (Mshrink OK)
0x8B8 = 00000007  (Pexec = kod wyjścia dziecka)   0x8BC = 0000900D
```

### ZNALEZIONY BLOKER: launch potrafi ZAMROZIĆ maszynę (do naprawy)

W obrazie `work/atos-v10-clean.img` uruchomienie `TOSTASK.PRG` z pełnym jądrem
zatrzymuje system w `tos_open_window()`: `kdbg_tos_load_stage` staje na 6,
`kernel_timer_ticks` przestaje rosnąć (Timer C nie chodzi — wygląda na podwójny
bus error / pętlę z IPL 7). Ten sam program na jądrze z HEAD (bez zmian 0.6)
działa i kończy się `pexec=-6`; `TOSTICK.PRG` (identyczna ścieżka okna) działa
na obu. Czyli: ścieżka otwierania okna TOS jest wrażliwa na układ/rozmiar
jądra i jedna konkretna kombinacja ją zabija.

Po dodaniu pod-etapów w `tos_open_window` (61 po `vid_enter`, 62 po
`kernel_wm_set_title`, 63 po `kernel_wm_app_surface`, 64 przed
`tos_composite_now`, 65 po nim) zatrzymanie wypada na **stage 64** — czyli w
`tos_composite_now()`. W innych przebiegach ten sam program przechodzi przez
okno i dochodzi do stage 100, więc to **wyścig**, nie deterministyczny błąd:
kompozytor wołany z loadera (kontekst shella, przed wejściem do gościa)
potrafi się zablokować, prawdopodobnie w starciu z `tos_composite_tick()` z
Timer C.

To jest **priorytet następnej sesji**: dopóki okno TOS może zawiesić całą
maszynę, żaden test launchera nie jest wiarygodny. Dalej od stage 64: co robi
`tos_composite_now()` (blit + `vid_flush`), czym różni się wołanie z loadera od
wołania z pętli głównej i czy `tos_composite_pending` nie jest ustawiany
równolegle z ISR.

### Diagnostyka dodana przy okazji (zostaje na stałe)

- `kdbg_tos_load_stage` — jak daleko doszedł loader (1 header, 2 TPA, 3 pamięć,
  4 basepage, 5 ekran, 6/7 okno, 8 stos, 100 wejście do gościa),
- `kdbg_tos_last_rc` — kod wyniku ostatniego uruchomienia (konsola bywa
  nieczytelna, a shellowy „TOS RC n" nie jest wtedy dostępny).

### Uwaga o ABI `Mshrink`

Pierwszy argument `Mshrink` jest **WORD** (EmuTOS `xsetblk(int n, void *blk,
long len)`, tablica dispatchu: 5 słów = 10 bajtów), a nie LONG. Test, który
pchał trzy LONGi, dostawał `EIMBA (-40)` dla poprawnego bloku — to nie był błąd
warstwy.

## 2026-10-28: te same programy w ŚWIECIE TOS (EmuTOS w oknie ATOS-a)

Metoda: `ATOS 2.1/work/build-and-probe.command` (wariant `full` + macierz
`work/programs.lst`): program z całym drzewem katalogów na dysku C: świata
(`tools/mk_tos_disk.py --tree`), start przez `EMUDESK.INF #Z`, zrzut ekranu
świata po ~50 s.  Konfiguracja: Mega ST + TF536 + 64 MB TT + ET4000, świat
mono 640x400.

| program | wynik w świecie | uwagi |
|---|---|---|
| SysInfo 8.36 | ✅ działa, klawiatura działa (spacja → menu) | |
| **Kobold 3.5** | ✅ **działa** — pełne okno, oba panele, C: widoczny | w personie: dzielenie przez zero |
| **Papillon 3.04** | ✅ startuje → pyta „Kein NVDI5 vorhanden… Trotzdem starten?” | wcześniej Panic: bus error w `vst_load_fonts` — **naprawione** w VDI świata (śmieciowy wskaźnik fontu bez GDOS → „0 fontów”, jak TOS) |
| **PixArt 4.52** | ✅ startuje, pasek menu PixArt4 File/Edit/Window/Modules/Options | |
| **Papyrus X** | ✅ startuje → komunikat „not correctly installed — register with PAP_KEY.PRG” | to zachowanie programu (rejestracja), nie błąd |
| Stardust | ❌ „Min RAM for this is 2MB.” | świat ma ~1,8 MB wolnego ST; gra i tak wymaga STE (DMA sound, rastry) → kandydat do trybu wyłącznego |
