# TOS w oknie — port EmuTOS do ATOS (plan, 2026-10-25)

## Decyzja: port, nie gość

Poprzednia propozycja („TOS-box": EmuTOS jako gość async w oknie) po audycie kodu
okazała się niewykonalna tanio: gość chodzi w trybie nadzorcy, jądro nie ma MMU,
więc EmuTOS przejąłby wektor Timer C (0x114), ACIA/IKBD i RAMDAC — ATOS straciłby
własny tick i wejście. Do tego brak wywłaszczania i brak sektorowego dostępu do
dysku (ATOS ma tylko `kfat_*` po ścieżkach).

Dlatego **kompilujemy EmuTOS do ATOS** (port), a nie uruchamiamy jego binarki:

- EmuTOS chodzi **jak zwykła aplikacja ATOS** — bez uprawnień nadzorcy, bez
  własnych wektorów, bez dotykania sprzętu;
- „sprzętem" dla niego jest **powierzchnia okna**, kolejka zdarzeń ATOS i system
  plików ATOS;
- cały GEM (AES/VDI/GEMDOS) zostaje EmuTOS — nie piszemy go od zera.

To jest dokładnie „emulacja w oknie": w oknie ATOS żyje świat TOS, a nie jeden
program łatany opcode po opcode.

## Co już jest udowodnione (2026-10-25)

`port/tosbox/` — build ze **źródeł** EmuTOS (`make`):

```
SEAM OK: EmuTOS VDI linked against ATOS (0 undefined)
text 55 496 B, data 8 B, bss 39 216 B
```

Czyli **cały VDI EmuTOS** (rysowanie: linie, wypełnienia, tekst, raster, mysz,
markery) kompiluje się naszym `m68k-elf-` i linkuje bez ani jednego brakującego
symbolu przeciw shimowi ATOS. To jest warstwa, która normalnie wymagałaby
miesiąca pisania od zera.

Zmierzonys szew (nie zgadywany — policzony z `nm -u` na obiektach VDI):

| element | co dostarcza ATOS |
|---|---|
| 12 symboli | `has_ste_shifter/tt_shifter/videl = 0`, `v_planes_shift`, `vblqueue`, `mousexvec`, `phys_work` (Vwk), `default_mform()`, `get_monitor_type()`, `get_palette()`, `get_pixel_size()`, `blitter_is_enabled` |
| 5 funkcji systemowych | `flush/invalidate_data_cache` (no-op na 000/030), `dos_alloc_anyram`/`dos_free` (arena 24 KB na fonty), `bzero_nobuiltin`, `memcpy/memmove/memset`, `Isqrt`, `mul_div_round` |
| 2 obiekty danych | `bios/lineavars.S` (Line-A + zmienne TOS), `bios/font.c` (wbudowane fonty) |
| ABI | EmuTOS wymaga `-mshort -fleading-underscore -Wa,--register-prefix-optional`; `__mulsi3/__divsi3` dostarcza `atos_math.c`, bo stock libgcc nie ma ich w tym ABI |

Pliki: `atos_vdi_glue.c` (shim), `atos_math.c` (pomocnicze 32-bit), `Makefile`
(build), `start.S` (tylko do sprawdzenia linku).

## Gdzie mieszka port (ustalone, bo to decyduje o wszystkim dalej)

ATOS **aplikacje** są obrazami `ASYSAPP0` ładowanymi pod zmienny adres, więc
muszą być PC-relative (Makefile: `-mpcrel`, `check_gui_apps` pilnuje, żeby nie
było absolutnych skoków/wskaźników). **Moduły jądra** (`*.SYS`) też są
PC-relative — `kernel_module.c` nie ma żadnej relokacji, obraz jest linkowany od
zera i wykonywany tam, gdzie wyląduje.

EmuTOS jest przeciwieństwem: to kod linkowany pod stały adres, z absolutnymi
odwołaniami w asemblerze i wspólnych globalnych (Line-A, `contrw`/`intin`).
Przebudowa VDI/AES na PIC to nie jest „dodanie flagi" — to przepisanie założeń
EmuTOS-u.

Wniosek: **port mieszka w jądrze ATOS** (stały adres, tak jak cały GEM ma
docelowo). Koszt: VDI ≈ 55 KB tekstu + 39 KB bss, AES ≈ podobnie, GEMDOS ≈ 30 KB
— jądro z 235 KB rośnie do ~360–400 KB, co na 4 MB ST-RAM jest bez znaczenia.
Zysk: zero relokacji, zero PIC-owych pułapek, a powierzchnia okna jest już w
jądrze (`kernel_wm_app_surface` / bufor TOS).

Alternatywa (osobny obraz z tablicą relokacji, jak `.PRG` — `mk_tosprg` już to
robi) zostaje w zapasie, gdyby port miał kiedyś wyjść z jądra.

## Stan integracji z jądrem (2026-10-25, wieczór)

VDI EmuTOS **kompiluje się i linkuje do jądra** (`TOS_OBJS += $(TOSBOX_OBJS)`,
`build/tosbox/*`): cały build `make TOS=1` przechodzi, a KERNEL.SYS z VDI ma
280 486 B (text 280 KB, bss 223 KB).  Dowód integracji jest w
`port/tosbox/atos_vdi_kernel.c` — plik ma własny blok GSX (kontrl/intin/ptsin/
intout/ptsout, bo w EmuTOS należą one do AES, nie do VDI), własny bufor 640×400
i funkcję `atos_vdi_selftest()`, która otwiera stację i rysuje.

**Znaleziony problem:** wywołanie `v_opnwk` **tak wcześnie** (w `kernel_main`,
przed warstwą przerwań i wideo) zawiesza maszynę — `kernel_timer_ticks` zostaje
0, czyli jądro nie dochodzi do startu timera. Dlatego wywołanie jest wyłączone
(`system/kernel_main.c` ma to opisane), a VDI i tak wypada z obrazu przez
`--gc-sections` (KERNEL.SYS wraca do 235 428 B). Port zostaje w buildzie i w
testach linkowania; **następny krok to otwarcie stacji z ścieżki okna** (po
inicjalizacji wideo i przerwań) i dopiero tam zdebugowanie tego zawieszenia —
najpewniej `v_opnwk` czeka na coś, czego w tym momencie nie ma (np. `Vsync`
albo paletę).

## Etapy

1. **VDI w oknie ATOS** (~1 sesja). Aplikacja ATOS otwiera okno z powierzchnią
   640×400 mono, ustawia `v_bas_ad` i `v_lin_wr` na tę powierzchnię, woła
   `v_opnvwk` i rysuje (`v_bar`, `v_gtext`, `vs_clip`). Kryterium: **w oknie
   widać rysunek wykonany przez VDI EmuTOS, tekst jego fontem 8×16**.
**Kontrakt wejścia VDI** (ustalony z `vdi/vdi_asm.S`): nie ma funkcji per
opcode — jest jedno wejście `GSX_ENTRY` (`_GSX_ENTRY`), a parametry idą przez
blok Line-A: `contrl[0]` = opcode, `contrl[1..2]` = liczba punktów wejścia i
wyjścia, `contrl[3..4]` = liczba intów wejścia i wyjścia, `contrl[6]` = uchwyt
stacji; wskaźniki `intin`/ptsin/intout/ptsout są w `lineavars`. Aplikacja ATOS
ustawia `v_bas_ad` i `v_lin_wr` na powierzchnię okna, woła `v_opnwk` (1), potem
`v_opnvwk` (100) i dopiero rysuje. To jest cały interfejs etapu 1.

2. **AES** (2–3 sesje). `aes/` + `rsrc_*`/`wind_*`/`objc_*`/`form_*`; ekran AES =
   powierzchnia okna (jeden GEM = jedno okno, zgodnie z tym, że AES EmuTOS jest
   jednoaplikacyjny). `shel_write` uruchamia `.PRG` przez loader ATOS.
3. **GEMDOS/BIOS** (1–2 sesje). `bdos/` na `kfat_*` (Fopen/Fread/Fsfirst/…),
   `Rwabs` → nowe sektorowe API ATOS (do dodania w jądrze), środowisko/basepage,
   `Pexec` → loader ATOS.
4. **Wejście i czas** (~1 sesja). Kolejka IKBD ATOS → `ikbd_*` EmuTOS; Timer C →
   `_hz_200`/VBL; klawiatura w oknie.
5. **Prezentacja** (~1 sesja). Kompozycja powierzchni gościa, paleta per okno,
   skalowanie, kursor.

Kryterium całości: **pulpit EmuTOS w oknie ATOS, z niego uruchomiony program TOS
rysuje w tym oknie, a zmiany w EmuTOS ograniczają się do `bios/atos.c`.**

## Zasady, żeby to nie wróciło do łatanie-po-programie

- Persona (`system/tos_prg.c`) zostaje jako szybka ścieżka dla prostych programów
  i jako pełnoekranowy EmuTOS; **nie dokładamy do niej nowych opcodów AES/VDI**
  (to zapisane w `docs/V10-STATUS.md` §15).
- Każdy etap ma kryterium weryfikowalne w Hatari (zrzut + licznik), nie „program
  ruszył".
- EmuTOS zostaje GPL-2.0+; atrybucja i wersja pinowane jak w
  `system/emutos_vdi_mono.c` (rewizja `e0f0c23`).

## Znany bloker persony (nie dotyczy portu)

Przy okazji prac nad Etapem 0.6 wyszedł **wyścig w `tos_composite_now()`**
wołanym z `tos_open_window()`: launch TOS potrafi zatrzymać całą maszynę
(`kernel_timer_ticks` stoi). Szegóły w `ATARISOFT-TESTY.md`. Warto naprawić, ale
portu to nie blokuje — tam kompozycją zajmuje się ATOS, a nie persona.
