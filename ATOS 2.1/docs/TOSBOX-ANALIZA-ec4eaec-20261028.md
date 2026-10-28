# TOSBOX — analiza zmian do `ec4eaec` i propozycja „TOS w oknie” (2026-10-28)

Podstawa: `git log 7909cfd..ec4eaec`, `docs/TOSBOX-MAPA-PAMIECI-20261027.md`
(§15–§22), `build/system/kernel.elf` (tablica symboli, build z 28.10 07:41),
`system/kernel_entry.S`, `system/world*.{c,S}`, `port/emutos/bios/{atos,biosmem,bios}.c`,
`include/config.h`, logi `atos2-tools/shots/rom/can*.log.out`.
Niczego nie budowałem ani nie uruchamiałem w Hatari — wszystko poniżej da się
sprawdzić w jednym przebiegu (§3).

---

## 1. Najważniejsze znalezisko: kanarki leżą w BSS jądra ATOS-a

Tablica symboli aktualnego `kernel.elf`:

| zakres | symbol | uwagi |
|---|---|---|
| `0x059C64` | `__bss_start` | |
| `0x07D4EC–0x07E4EC` | `nearest.1` (4 KB) | `static` w `png_icon_convert()` (`system/png_icon.c:218`) |
| `0x07E4EC–0x07EBE8` | `blue/green/red/valid/cached_palette` | ten sam cache palety |
| `0x07EBEA–0x07EC35` | `g_world_load_calls`, `g_world_running`, `world_trap_*`, `g_world_load_stage`, `g_world_entry`, `world_st_pool` | zmienne, które w §15/§17 „czytały zera” |
| `0x07EC46` | `__bss_end` = `__image_memory_end` | |

**Kanarki `0x7E000`, `0x7E100`, `0x7E200`, `0x7E300` (i dalsze `0x7E4xx–0x7E8xx`)
siedzą wewnątrz `nearest[]` i tablic palety jądra.** Wcześniejsza tabela w §2
mapy (`__image_memory_end = 0x086710`) jest nieaktualna — jądro jest dziś
mniejsze, a obszar „podejrzany” to po prostu koniec BSS jądra.

`system/kernel_entry.S`, pierwsze instrukcje jądra:

```asm
kernel_entry:
    lea __bss_start,%a0
    lea __bss_end,%a1
0:  cmpa.l %a1,%a0
    bhs.s 1f
    clr.b (%a0)+          ; <- ręczna pętla, nie memset
    bra.s 0b
1:  jmp kernel_main
```

To jest dokładnie „ręczna pętla poza ścieżką C”, której szukał §18 — tylko
**po stronie jądra, nie świata**. Ślad `ATOS_MEMSET_TRACE` był wpięty w
`memset.S` **świata**, więc z definicji nie mógł jej zobaczyć.

### Co to wyjaśnia naraz

1. **Wszystkie** kanarki w ST są zerami, niezależnie od tego, kiedy zostały
   zapisane — bo kasowanie dotyczy całego `[__bss_start, __bss_end)`.
   Bisekcja §19–§22 nie mogła zbiegać: każdy punkt da „wymazany” (albo „nie
   zapisany”), bo wszystkie leżą w tym samym zakresie.
2. `g_world_load_calls = 0`, `stage/entry/tt_bytes = 0` (§15, §17) — ta sama
   pętla, te same granice.
3. `boot_stage = 3` w tablicy hosta **przeżywa** — bo tablica leży w TT
   (`0x03F00040`), poza BSS. To jedyna obserwowana wartość spoza zakresu.
4. CPU stoi w `stop` wewnątrz jądra (§8: `PC=0x0002067C`; w obecnym buildzie
   `kernel_fault` = `0x20674`, z `stop #0x2700`) — czyli w kodzie ATOS-a,
   nie świata.

### Hipoteza robocza H1

Po przejęciu maszyny przez świat **jądro ATOS-a zostaje uruchomione od nowa**
(ponowne wejście w `kernel_entry` — bezpośrednio albo przez ścieżkę ROM →
ładowanie `KERNEL.SYS`), pętla czyści BSS, `kernel_main` utyka zanim dojdzie do
`world_load()` (brak przerwań, bo MFP/wektory są już świata) i zostaje w `stop`.

Alternatywa H2: świat pisze w ten zakres. Słabsza — wymagałaby przypadkowej
zbieżności granic czyszczenia z `__bss_start/__bss_end` jądra.

**Nie zgadujemy dalej — §3 rozstrzyga to jednym przebiegiem.**

---

## 2. Zasada na przyszłość: kanarek nie może leżeć w cudzym obiekcie

Kanarek w BSS jądra mierzy jednocześnie trzy rzeczy: zapis świata, pracę jądra
(`png_icon_convert` legalnie pisze `nearest[]`, często zerami — indeks palety 0)
i restart jądra. Wynik jest zawsze dwuznaczny.

Propozycja: **stała strona diagnostyczna** należąca do nikogo innego:

- w świecie: ogon rezerwy ekranu w puli ST — `screen + 0x7D00 … screen + 0x7FFF`
  (768 B; ekran mono ma 32 000 B = `0x7D00`, rezerwa to `0x8000`, `membot`
  zaczyna się dopiero od `+0x8000`, więc świat sam tego nie zaalokuje),
- w TT: `0x03F00400–0x03F007FF` (wolna część 2 KB zarezerwowanych na tablicę
  hosta) — przetrwa restart jądra i ROM-u,
- `world.c` publikuje adres strony w tablicy hosta (`diag_base`), a kanarki
  w świecie piszą pod `atos_host->diag_base + n*4` zamiast stałych `0x7Exxx`.

---

## 3. Przebieg rozstrzygający (jeden)

### 3.1 Zmiany w kodzie (małe)

1. W `atos_machine_detect()` oprócz `0x7E000` zapisać kontrolę **poza BSS
   jądra**: `0x3F18 = 0xC0DE` (niski obszar świata) i
   `*(ULONG*)0x03F00400 = 0xC0DEC0DE` (TT, poza tablicą).
2. W `kernel_main()` licznik startów jądra **w TT**:
   `(*(volatile uint32_t *)0x03F00404)++` jako pierwsza instrukcja
   (TT nie jest czyszczone przez `kernel_entry` ani przez ROM).

### 3.2 Komendy debuggera Hatari

```
history on
b pc = $20020 :once          ; kernel_entry (sprawdzić adres: nm kernel.elf | grep kernel_entry)
b pc = $20674                ; kernel_fault
b ($7e000).w ! ($7e000).w :trace   ; każda zmiana słowa: wypisz PC i kontynuuj
```

Po trafieniu (albo po 20 s, jeśli nic nie trafi):

```
r
history 64
memdump 0x3f18 2
memdump 0x3f00400 8
memdump 0x59c64 16
memdump 0x7ec40 16
```

Pierwsze trafienie `b pc = $20020` jest normalnym startem z ROM-u — liczy się
**drugie** (stąd `:once` + ręczne ponowienie po skoku do świata albo warunek
`&& ($3f00040).l = 3`).

### 3.3 Interpretacja wyników

| obserwacja | wniosek | dalej |
|---|---|---|
| drugie trafienie w `kernel_entry`, licznik `0x03F00404` = 2, `0x3F18` = `C0DE` | **H1**, restart samego jądra bez ROM | `history 64` pokazuje, kto skoczył; patrz §4.1 |
| licznik = 2, `0x3F18` = 0 | **H1**, restart przez ROM (czyści też niski RAM) | szukać skoku przez wektor `0x4` / `reseth` ROM-u |
| `kernel_fault` trafia przed zerami | wyjątek świata obsłużony przez ATOS | `r` + ramka = typ i PC wyjątku |
| `:trace` pokazuje zapis `0` z PC w obrazie świata (`0x03000800+`) | **H2** — konkretna instrukcja świata | `nm` obrazu świata na tym PC |
| nic nie trafia, a `0x7E000` = 0 | odczyt nie przez CPU (DMA, emulator) | sprawdzić `memdump` przed/po `screenshot` |

---

## 4. Naprawa — zależnie od wyniku

### 4.1 Jeśli H1 (restart jądra)

Świat nie może mieć żadnej drogi do kodu ATOS-a poza tablicą hosta.
Kandydaci do zamknięcia (do potwierdzenia `history`):

- **wektory 32–255** — `world_enter()` podmienia tylko 2–31 na `world_trap`;
  TRAP #n, MFP (`0x100–0x13C`) i wektory użytkownika do czasu instalacji przez
  EmuTOS wskazują na handlery ATOS-a (`kernel_trapN` → `kernel_fault`).
  Poprawka: **wszystkie** wektory 2–255 → `world_trap` przed skokiem.
- **ścieżki „reboot”** EmuTOS-a (`panic` → zimny start, `Supexec(reset)`,
  skok przez `0x4`) — w `MACHINE_ATOS` zamienić na wywołanie hosta
  `atos_host->world_exit(code)`, nigdy skok przez wektor resetu.
- **PMMU**: `_boot` świata robi `PMOVE` zera do `TC`. W Hatari bez `--mmu`
  to no-op, ale na prawdziwym TF536, jeśli ATOS działa z włączonym MMU
  (`boot/mmu_boot.c`, mapowanie obrazu pod `0xE00000`), świat odcina ATOS-owi
  jego mapowanie. W `MACHINE_ATOS_THREAD` ta instrukcja musi zniknąć.

### 4.2 Jeśli H2 (świat pisze w BSS jądra)

PC z `:trace` wskaże instrukcję; najpewniej wskaźnik liczony od `phystop`
lub `v_bas_ad` z wartości sprzed `bmem_init`.

---

## 5. Propozycja: „TOS w oknie” z kompatybilnością

### 5.1 Diagnoza strukturalna

Dziś świat jest budowany z `CONF_ATARI_HARDWARE = 1` (`config.h`, blok
`MACHINE_ATOS` — wbrew własnemu komentarzowi „all Atari chips are disabled”).
Taki EmuTOS **przejmuje maszynę**: robi `mfp_init`, instaluje VBL/HBL/Timer C,
ustawia `VBR=0`, wyłącza PMMU, programuje Shifter i ACIA. To jest tryb
**wyłączny (pełnoekranowy)**, a nie okno — i każda z ostatnich 22 iteracji
walczyła z jego skutkiem ubocznym (brak VBL, wektory, strona 0, MFP, a teraz
restart jądra).

W oknie **właścicielem sprzętu musi zostać ATOS**, a świat dostaje sprzęt
wyłącznie przez tablicę hosta.

### 5.2 Dwa tryby zamiast jednego

| | **Okno** (parawirtualny) | **Wyłączny** (pełny ekran) |
|---|---|---|
| EmuTOS | `MACHINE_ATOS`, `CONF_ATARI_HARDWARE = 0` | dzisiejszy build (pełne Atari) |
| sprzęt | ATOS (MFP, VOFA, IKBD, dysk) | świat |
| zegar | `pending_ticks` → `atos_ticks_consume` (już jest) | Timer C/VBL świata |
| ekran | bufor w puli świata → kompozytor ATOS (`kgfx_blit_mono/planar` z persony) | Shifter / bezpośrednio |
| wejście | bajty IKBD z kolejki hosta (już jest w `atos.h`) | ACIA |
| powrót do ATOS | przełączenie z Timer C | tylko reset / skrót sprzętowy |
| do czego | GEM, aplikacje, narzędzia, większość PRG | dema, gry z rastrami, sync-scroll |

Kod dzisiejszego przejęcia nie idzie do kosza — to gotowy tryb wyłączny.

### 5.3 Izolacja przez PMMU 68030 (ATOS już ją ma)

`boot/mmu_boot.c` ustawia `TC = 0x80F09800` — strony **32 KiB**. To
dokładnie rozmiar „niskiego obszaru OS” TOS-a (`0x0000–0x7FFF`). Wystarczy
**drugie drzewo tłumaczenia na świat**:

| logiczny (świat) | fizyczny | prawa |
|---|---|---|
| `0x000000–0x007FFF` (strona 0 + sysvary + basepage + `.low_stram`) | prywatny blok 32 KB świata | RW |
| `0x008000–0x07FFFF` (bufory BIOS-u, jądro ATOS) | tożsamościowo | **nieważne** (albo WP) |
| pula ST świata | tożsamościowo | RW |
| reszta ST | — | nieważne |
| okno TT świata `0x03000000–0x043FFFFF` | tożsamościowo | RW |
| `0xFF8000–0xFFFFFF` (I/O) | — | **nieważne → emulacja** |

Co to daje:

1. **Bez kopiowania strony 0** — przełączenie kontekstu to `PMOVE CRP` +
   `PFLUSHA` (+ `MOVEC VBR`, jeśli ATOS używa innego). Obie strony mogą mieć
   `VBR = 0`; o tym, czyja tablica wektorów jest pod adresem 0, decyduje MMU.
   Dwa światy (dwa okna TOS) stają się możliwe.
2. **Ochrona jądra** — każdy zapis świata w pamięć ATOS-a to natychmiastowy
   bus error z dokładnym PC. Błąd z §15–§22 zostałby złapany pierwszego dnia.
3. **Emulacja sprzętu dla „niegrzecznych” programów** (pułapka + emulacja):
   zapis `0xFF8240–5E` → paleta okna; `0xFF8201/03` → nowe źródło bufora okna;
   `0xFF8260` → tryb okna; odczyty MFP/ACIA → stan wirtualny. Kosztowne, ale
   tylko dla programów, które naprawdę dotykają sprzętu.

Warunki do sprawdzenia przed startem prac:
- TF536 ma pełne MC68030 (nie EC030 bez MMU),
- Hatari uruchamiany z `--mmu on` (dziś w `boot_world6.py` / `run-tf536.sh`
  tego nie ma, więc wszystkie `PMOVE` są tam no-opami),
- ATOS w ISR przełącza `CRP` na swoje drzewo na wejściu i wraca na wyjściu
  (albo używa `SRP` z `TC.SRE = 1` — wtedy świat musi działać w trybie
  użytkownika, co psuje zgodność z TOS; **wariant z przełączaniem CRP jest
  prostszy**),
- kompozytor ATOS czyta bufor ekranu świata pod adresem **fizycznym**
  (pula jest tożsamościowa, więc dziś bez zmian).

### 5.4 Poziomy zgodności (co obiecujemy)

| poziom | programy | mechanizm | tryb |
|---|---|---|---|
| 1 | GEM/TOS przez VDI/AES/GEMDOS/BIOS/XBIOS | EmuTOS w świecie | okno |
| 2 | czytające sysvary (`_hz_200`, `_v_bas_ad`), Line-A | prywatna strona 0 (MMU) | okno |
| 3 | piszące wprost paletę / bazę ekranu / tryb | pułapka I/O + emulacja | okno (wolniej) |
| 4 | dema, rastery, sync-scroll, własne MFP/HBL | przejęcie maszyny | wyłączny |

### 5.5 Kolejność (każdy krok z kryterium „zrobione”)

1. **Rozstrzygnąć H1/H2** (§3). Kryterium: znany PC, który czyści BSS jądra.
2. **Wszystkie wektory 2–255 → `world_trap`** przed skokiem; `world_exit`
   zamiast ścieżek reboot. Kryterium: licznik startów jądra w TT = 1 po 60 s.
3. **Build okienkowy** `CONF_ATARI_HARDWARE = 0` + hooki z `atos.h`.
   Kryterium: selftest w zwykłym Hatari ST mono (TOSBOX-WNIOSKI §4.1) pokazuje
   pulpit EmuTOS identyczny z referencją (porównanie skryptem).
4. **Wątek bez MMU**: przełączanie z Timer C, strona 0 kopiowana (persona już
   to umie), ekran → okno WM. Kryterium: pulpit świata w oknie, ATOS dalej
   reaguje na mysz.
5. **Drzewo MMU świata** (§5.3) zamiast kopiowania strony 0, kernel jako
   nieważny. Kryterium: zapis testowy świata pod `0x7E000` = bus error z PC.
6. **Emulacja I/O** (poziom 3), zaczynając od palety i `0xFF8201/03`.

---

## 6. Drobne uwagi do ostatnich commitów

- `config.h`, blok `MACHINE_ATOS`: komentarz opisuje świat bez chipów Atari,
  a kod wymusza `CONF_ATARI_HARDWARE 1`. Warto rozdzielić na
  `MACHINE_ATOS_WINDOW` (0) i `MACHINE_ATOS_EXCLUSIVE` (1), żeby było widać,
  który tryb jest budowany.
- Kanarki `0x7E000–0x7E800` w `atos.c`, `biosmem.c`, `bios.c`, `bdosmain.c`
  piszą w `nearest[]`/paletę jądra — **psują stan ATOS-a**, jeśli świat kiedyś
  wróci do jądra. Usunąć je przed krokiem 4, zastąpić stroną diagnostyczną (§2).
- §2 mapy pamięci podaje `__image_memory_end = 0x086710`; obecnie `0x07EC46`.
  Pula ST świata zaczyna się więc niżej niż w tabeli §6b — warto dopisać, że
  adresy w §2/§6b są z innego builda.
- Sprostowania §16→§17 i §21→§22 są dobrze oznaczone; po tej analizie §18–§22
  wymagają jednej wspólnej adnotacji: „pomiary w BSS jądra, wynik nierozróżnialny”.
