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

---

## 7. Aktualizacja po §23–§25: dlaczego zapisy świata do ST „nie lądują” (2026-10-28, 13:05)

§25 pokazał, że zapisy świata pod `0x1000–0x1F000` nie są widoczne
w `memdump`, a zapis w TT jest. Przyczyna jest najpewniej w `bios/memory.S`:

- świat jest RAM-TOS-em (`TARGET_PRG` ⇒ `EMUTOS_LIVES_IN_RAM = 1`),
- dlatego **cały** `memconf` (razem z poprawką `MACHINE_ATOS` z `2948e94`)
  jest w `#if !EMUTOS_LIVES_IN_RAM` — **dla świata nie kompiluje się wcale**,
- świat idzie ścieżką `memchk`, która robi:

  ```asm
  move.b  memctrl.w, d6           ; bajt 0x424 ze strony 0 odziedziczonej po ATOS-ie
  ...
  move.b  d6, 0xffff8001.w        ; CONF_WITH_ST_MMU: zapis do kontrolera pamięci ST
  ```

ATOS nie jest TOS-em i nie ustawia `memctrl` (`0x424`) — najpewniej jest tam 0,
czyli „2 banki po 128 KB”. Hatari (`stMemory.c`,
`STMemory_MMU_Config_WriteByte` → `memory_map_Standard_RAM`) po takim zapisie
**przemapowuje banki ST**: dostęp CPU do ST trafia pod inne adresy fizyczne,
a debuggerowy `memdump` czyta RAM fizycznie, bez tej translacji. TT nie
przechodzi przez kontroler ST, więc działa. To tłumaczy naraz:

- kanarki w ST „nie lądują”, a `0x03F00400` w TT przeżywa (§25),
- `0x8000 = 0x4153` — dane świata spod innego adresu logicznego,
- pułapkę pod `0x3F00`, która „nie była wykonywalna” (§11): CPU pobierał
  instrukcje spod przemapowanego adresu,
- martwy ATOS po przejęciu: jego dane w ST są dla CPU w innym miejscu.

**Poprawka (wprowadzona w drzewie, niezacommitowana):** w `memory.S` dla
`MACHINE_ATOS` zapis `move.b d6,0xffff8001.w` w ścieżce `memchk` jest
wyłączony, a `d6 = 0` (fałszywy `memctrl`, sprzęt nietknięty). Wymaga
dopisania do `port/patches/0001-machine-atos.patch`.

**Weryfikacja bez przebudowy:** `work/probe-mmuconf.command` uruchamia
obecny obraz (`world-go.img`) z `--trace mem` i wypisuje każdy zapis
`$ffff8001` z PC. Zapis z `pc=30xxxxx` (obraz świata) = potwierdzenie.
Po przebudowie z poprawką ten sam skrypt powinien nie pokazać żadnego zapisu
świata, a kanarki z §25 powinny być widoczne pod swoimi adresami.

Wniosek ogólny dla trybu okienkowego: każdy zapis świata do rejestrów
`$FFxxxx` jest potencjalnie destrukcyjny dla ATOS-a. Dopóki nie ma izolacji
MMU (§5.3), w buildzie `MACHINE_ATOS` należy wyszukać i wyłączyć wszystkie
zapisy do I/O w ścieżce startu (`grep -n "0xffff8" bios/*.S bios/*.c`).

---

## 8. POTWIERDZONE pomiarem: świat przeprogramowuje kontroler pamięci ST (2026-10-28, 14:10)

Przebieg `work/probe-mmuconf.command` (konfiguracja jak `run-tf536.sh`:
Mega ST, 68030/32 MHz, TF536, 4 MB ST + 64 MB TT, VOFA/ET4000 mono, IDE;
obraz `world-go.img`), Hatari `--trace mem,io_write,cpu_exception`.
Surowy ślad: `work/probe-mmuconf.trace` (18 816 linii).

```
8:   mmu write memory config ff8001 val=0x0a  2048+2048 KB  pc=e0010c   <- ROM ATOS (poprawnie)
10:  mmu write memory config ff8001 val=0x0a  2048+2048 KB  pc=e00198   <- ROM ATOS
310: IO write.b $ffff8001 = $00 pc=3000954                              <- ŚWIAT (_boot/memchk)
311: mmu write memory config ff8001 val=0x00  128+128 KB    pc=3000954
```

Od linii 311 Hatari mapuje ST jako 2 × 128 KB: każdy dostęp CPU do ST trafia
gdzie indziej niż `memdump`. To wyjaśnia §11, §15–§25 w całości (kanarki,
„niewykonywalne” `0x3F00`, zera w zmiennych jądra, martwy ATOS).
Poprawka z §7 (`memory.S`, ścieżka `memchk`) jest dokładnie na tę instrukcję.

### Pozostałe zapisy świata do sprzętu ATOS-a (PC w `0x030xxxxx`)

| rejestry | ile | co to jest | skutek dla ATOS-a |
|---|---|---|---|
| `$fffffa01–$fffffa2d` | ~70 + 8129× `$fffffa11` | pełna inicjalizacja MFP + jego ISR | Timer C/D, maski i wektory ATOS-a nadpisane |
| `$ffff8604/$ffff8606` | 20 | DMA + FDC: `D0` (force int), `0B` (restore), `13` (seek) | świat steruje stacją dyskietek ATOS-a |
| `$ffff8800/$ffff8802` | 4 | PSG port A (wybór napędu) | jw. |
| `$fffffc00–$fffffc04` | 6 | reset ACIA IKBD i MIDI | ATOS traci klawiaturę/mysz |

Potem (linia 685) PC świata przechodzi z `0x0300d602` do ST (`0x569a8`, czyli
w kod jądra ATOS-a widziany przez złą mapę banków), „ślizga się” do `0x3FFFFE`,
bus error na `0x400000`, a świat kończy w pętli `0x030146e8` z działającymi
przerwaniami MFP/VBL. To skutek przemapowania, nie osobny błąd.

### Wniosek dla trybu okienkowego

Ślad daje gotową listę rzeczy do wyłączenia w buildzie `MACHINE_ATOS`
(albo wprost `CONF_ATARI_HARDWARE = 0`): kontroler pamięci, MFP, FDC/DMA,
PSG, ACIA. Ten sam probe po każdej zmianie powinien pokazywać **zero** linii
`IO write` z PC świata — to jest mierzalne kryterium kroku 3 z §5.5.

---

## 9. Weryfikacja poprawki `memory.S` (2026-10-28, 14:20)

Ten sam probe, obraz `world-probe.img` zbudowany z poprawką §7
(commit `1616543`), bez `--mmu on`:

| pomiar | przed (`world-go.img`) | po (`world-probe.img`) |
|---|---|---|
| zapis `$ffff8001` ze świata | **`$00`, pc=`3000954`** | brak (tylko 2× ROM `0x0a`) |
| kanarek ST `0x10000` | 0 | **`C0DE`** |
| znaczniki `0x3F10–0x3F17` | — | **`A711 A712 A713 A714`** (doszedł do `biosmain`) |
| PC na końcu | pętla `0x030146e8` po ślizgu przez ST do `0x400000` | `0x0300aa34` (pętla oczekiwania w świecie, SR=2300) |
| ślizg PC przez ST | tak (linia 685 śladu) | nie |

Uwaga do sprostowania w `7b4df41` („artefakt `--mmu on`”): przebieg
`world-go.img` z §8 był **bez** `--mmu on` i pokazał zapis `$ffff8001 = 0`
z PC świata. Flaga `--mmu on` mogła dokładać własne efekty w §23–§25, ale
przyczyną zerowego ST w buildach sprzed `1616543` był ten zapis; usunęła go
poprawka w `memchk`.

### Co świat nadal robi ze sprzętem ATOS-a (z PC w obrazie świata)

| rejestry | ile | znaczenie |
|---|---|---|
| `$fffffa01–2d` | ~80 + 4402× ISRB | MFP: init, Timer C/D, własne ISR |
| `$ffff8604/8606`, `$ffff8609/0b/0d` | 54 + 73 + 24 | FDC + **adres DMA** — świat odpala transfery DMA stacji dyskietek |
| `$ffff8800/8802` | 13 + 13 | PSG port A (wybór napędu) |
| `$fffffc00–04` | 6 + 16× `$fffffc02` | reset ACIA i **komendy do IKBD** (tryb myszy itp.) |
| `$ffff8240` | 2 | paleta Shiftera |

To jest lista „do wyłączenia” dla trybu okienkowego (§5.5 krok 3).
W `config.h` jeden przełącznik `CONF_ATARI_HARDWARE = 0` wyłącza je wszystkie
(`CONF_WITH_MFP`, `_FDC`, `_ACSI`, `_IKBD_ACIA`, `_MIDI_ACIA`, `_YM2149`,
`_ATARI_VIDEO`, `_ST_MMU`, …). W zamian EmuTOS potrzebuje od warstwy
`atos.c`: zegara (już jest `atos_ticks_consume`), bajtów IKBD (jest w
`atos.h`), ekranu (jest) i dysku (jest `atos_rw`). Kryterium: probe pokazuje
**0** linii `IO write` z PC świata, a `boot_stage`/znaczniki rosną jak teraz.

---

## 10. Tryb okienkowy `MACHINE_ATOS_WINDOW` — pierwsze pomiary (2026-10-28, 14:45)

Pętla: `work/build-and-probe.command` (build świata w kopii `port/emutos`,
`make emutos.img ELF=1 DEF='-DTARGET_PRG -DMACHINE_ATOS -DMACHINE_ATOS_THREAD
[-DMACHINE_ATOS_WINDOW]'`, `make TOS=1 build/system/KERNEL.SYS`, instalacja
obu do kopii `world-probe.img`, probe z `--trace mem,io_write,cpu_exception`).

| | `thread` | `window` |
|---|---|---|
| `emutos.img` | 575 KB | 475 KB |
| zapisy I/O z PC świata | ~6 500 | **0** |
| `kernel_timer_ticks` t=45→50 s | 0x31 → 0x31 (ATOS martwy) | 0x6E0 → 0x870 (**ATOS żyje**) |
| `ticks_taken` świata | 0 | 0x653 → 0x7E3 |

Zmiany:
- `config.h`: `MACHINE_ATOS_WINDOW` ⇒ `CONF_ATARI_HARDWARE 0`,
- `atos.c`: w oknie bez `VEC_VBL/VEC_HBL`; `atos_window_take_host_irqs()`
  oddaje ATOS-owi autowektory 24–31 i wektory urządzeń 64–255 z
  `host_vectors` (nowe pole tablicy hosta = `atos_page0` w `world.c`).

Znaleziony problem: po starcie świat obniża IPL i pierwszy VBL (wektor 28)
idzie w zapisany wektor ATOS-a = stub ROM-u `bra.s *` pod `0xE00208`
(`biosmain+0x19c`). Timer C ATOS-a dalej działa i woła `consume_ticks`, więc
`ticks_taken` rośnie, ale główny kod świata stoi. Poprawka: wektory 26 (HBL)
i 28 (VBL) w oknie → `just_rte` świata. Kryterium następnego przebiegu: PC
na końcu w obrazie świata (nie `0xE00208`), `vdi_calls` > 0.

---

## 11. KAMIEŃ MILOWY: pulpit GEM świata w trybie okienkowym (2026-10-28, 15:00)

Po poprawce wektorów 26/28 → `just_rte` (§10), przebieg `build-and-probe`
(wariant `window`), Mega ST + TF536 + 64 MB TT + VOFA/ET4000:

- zapisy I/O z PC świata: **0**,
- `kernel_timer_ticks` (ISR Timer C ATOS-a) rośnie: 0x6D8 → 0x868 w 5 s,
- `ticks_taken` świata rośnie: 0x64A → 0x7DB,
- PC w obrazie świata (AES: `_ctlmgr`, `_insert_process`, `_stop_until_interrupt`),
- **bufor ekranu świata (`0x85D00`) zawiera pulpit EmuTOS**: menu
  Desk/File/View/Options, tło, kosz, drukarka, kursor myszy
  (`work/bp-window-screen.png`, zrzut z pamięci przez `savebin`).

Co jeszcze NIE działa (następne kroki):
1. **Główna pętla ATOS-a stoi** — po `world_enter` CPU należy do świata,
   ATOS żyje tylko w przerwaniach (Timer C, IKBD). Potrzebne przełączanie
   kontekstu: świat jako wątek, powrót do ATOS-a z ISR Timer C
   (strona 0 i VBR jak persona `tos_async_*`).
2. **Ekran nie trafia na ekran ATOS-a** — `flush`/`set_color` w `world.c` to
   zaślepki; trzeba podpiąć `kgfx_blit_mono` do okna WM.
3. **Brak dysku C:** — `read_sectors` zwraca EREADF (stąd brak ikon napędów).
4. **Brak wejścia** — `ikbd_read` zwraca 0.
5. Burza HBL (~1,8 mln/45 s): świat schodzi do IPL 0; do rozważenia
   maskowanie HBL (IPL 3 jak w TOS) dla wydajności.

---

## 12. PROGRAM TOS W OKNIE ATOS-a (2026-10-28, 16:00)

Konfiguracja: Mega ST + TF536 (68030/32 MHz) + 4 MB ST + 64 MB TT + VOFA/ET4000
800x600x8, pełny obraz ATOS-a (`atos-v2.img` + bieżący build, `DESKTOP.APP`).

Stan (zmierzone, `work/build-and-probe.command full`):
- pulpit ATOS-a działa, pętla główna jądra i plastry świata rosną razem,
- okno **„TOS”** (WM ATOS-a) pokazuje ekran świata (640x400 mono),
- świat ma **dysk C:** = `\SYSTEM\TOSDISK.IMG` (obraz AHDI w pliku, 12 MB GEM),
- `EMUDESK.INF` z `#Z` uruchamia **SYSINFO.PRG 8.36** (prawdziwy program
  TOS/GEM) — działa w oknie, czyta pamięć, cookie jar, zegar,
- **klawiatura**: spacja z hosta → `SysInfo Menu` w oknie.

Zmiany:
- `world_jump.S`/`kernel_entry.S`: plaster świata z pętli głównej
  (`world_run_slice`), wywłaszczenie z Timer C (`world_timer_c`), wejście
  do usług jądra bez wywłaszczenia (`g_world_in_host_call`),
- `world.c`: dwie strony 0, `world_present` (okno WM, pseudo-pid
  `0x7fff0002`), dysk przez `kfat_read_cursor`/`kfat_write_path_at`
  z IPL 5 na czas wywołania, wejście jako bajty IKBD (`world_keyboard`,
  `world_mouse`) podpięte w `kernel_exception.c`,
- świat: `atos_rw` maskuje flagi `RW_*` (getbpb dodaje `RW_NOMEDIACH|
  RW_NOTRANSLATE`), `bootdev` = C: w oknie, `bootflags` bez SKIP,
  opcjonalny log KDEBUG do TT (`-DATOS_KLOG`, `work/.extradef`),
- `tools/mk_tos_disk.py`: obraz C: (16-bitowe `nsects` w BPB, sektor
  główny NIE wykonywalny), `--autorun`.

Znane braki / następne kroki:
1. Mysz: kod gotowy (`world_mouse`, pakiety względne), niezweryfikowany —
   Hatari nie ma wstrzykiwania ruchu myszy przez FIFO.
2. Wyjście z programu / zamknięcie okna „TOS” — brak obsługi (okno zostaje).
3. Uruchamianie wskazanego programu z pulpitu ATOS-a (dziś: `#Z` w INF).
4. Kolor (ST low/medium) — dziś tylko mono 640x400.
5. `port/patches/0001-machine-atos.patch` do odświeżenia.

---

## 13. Prędkość świata w oknie vs Atari ST 8/16 MHz (2026-10-28, 19:05)

Benchmark `TOSBENCH.PRG` (`system/tosbench.c`): ten sam plik na maszynie
referencyjnej (Hatari STE + EmuTOS 256k, dysk GEMDOS) i w świecie ATOS-a.
Każdy test 2 s według `_hz_200` maszyny.  Świat: Hatari Mega ST + TF536
(68030/32 MHz) + 64 MB TT + ET4000, pulpit ATOS-a działa obok.

| test | ST 8 MHz | ST 16 MHz | świat przed | **świat po** | po / ST8 | po / ST16 |
|---|---|---|---|---|---|---|
| cpu (pętle dbra/s) | 5 985 | 12 140 | 24 475 | **30 960** | 5,2× | 2,6× |
| pamięć (KB/s, movem) | 1 560 | 3 160 | 2 704 | **3 368** | 2,2× | 1,07× |
| v_gtext 40 zn./s | 3 420 | 6 936 | 6 799 | **9 004** | 2,6× | 1,30× |
| v_bar 200x100 /s | 3 293 | 6 678 | 6 518 | **8 690** | 2,6× | 1,30× |
| vro_cpyfm 320x200 /s | 3 051 | 6 187 | 5 988 | **7 836** | 2,6× | 1,27× |
| dysk C: (KB/s) | — (GEMDOS emul.) | — | 322 | **742** | | |

Optymalizacje (wszystkie zmierzone tym samym benchmarkiem):
1. **HBL jak w TOS** (`atos_hbl`): przerwanie podnosi IPL do 3, zamiast
   `rte` przy każdej linii (~40 000/s) — główny zysk cpu/VDI (+28…34%).
2. **Ekran świata w TT-RAM** (`0x03EF0000`): VDI rysuje w szybkiej pamięci,
   nie przez 8-MHz szynę ST TF536.
3. **Wyświetlanie tylko zmienionych wierszy** (`world_present`).
4. **Dysk C: sektorami bezpośrednio** (`kfat_extents_path` + `kblock_*`,
   paczki po 8 sektorów) zamiast ścieżki FAT na każdy sektor: 2,3×.
5. **Zegar świata dogania po wywołaniu hosta** (`world_host_call_leave`):
   wcześniej seria I/O zamrażała `_hz_200`.
6. **Pula alt-RAM dla świata** (14 MB TT, `0x03100000–0x03EF0000`):
   programy z flagami TT w nagłówku ładują się do szybkiej pamięci.

Eksperymentalnie: `\SYSTEM\WORLD.TT` = wszystkie programy w TT-RAM.
Pamięć +31% (4 440 KB/s), ale VDI spada do kilkuset/s — prawdopodobnie
24-bitowe maskowanie adresów w ścieżce AES/VDI świata; **domyślnie wyłączone**.

Wniosek: grafika i GEM ≈ **ST 16 MHz z zapasem 30%** (2,6× ST 8 MHz),
procesor 2,6× ST 16 MHz.  Ograniczeniem pamięci jest szyna ST dla programów
w ST-RAM (TF536).

## 14. Wspólne dane ATOS ↔ TOS: dysk H:, dwuklik, zapis, okno (2026-10-28, 21:10)

**Model:** program TOS leży w zwykłym katalogu na pulpicie ATOS-a.  Dwuklik
(`kernel_tos_start_async` → `world_request_run`) robi z tego katalogu
**dysk H: świata** i każe agentowi `ATOSRUN.PRG` uruchomić `H:\PROGRAM.PRG`
przez `shel_write` (dokładnie jak pulpit TOS).  Katalog jest piaskownicą:
`..` jest obcinane w świecie (`hostfs.c: hpath`) i odrzucane drugi raz
w jądrze (`world_fs_join`) — test `Fcreate("H:\..\..\ESCAPE.TXT")` tworzy plik
w katalogu programu, nie wyżej.

**Uprawnienia zapisu (krok 3):** domyślnie H: jest tylko do odczytu (EACCDN,
jak zabezpieczona dyskietka).  Plik `TOS.CFG` w katalogu programu z linią
`WRITE=1` (także `WRITE=YES/ON`) pozwala programowi pisać **tylko w tym
katalogu**: Fcreate, Fopen 1/2, Fwrite, Fseek, Fdelete, Dcreate, Ddelete,
Frename (w obrębie H:; między dyskami ENSAME).  Plik otwarty do zapisu jest
trzymany w całości w pamięci jądra (do 8 MB) i zapisywany `kfat_save_path`
przy Fclose — przerwany program zostawia stary plik, nie poszarpany.
Plik z atrybutem read-only i otwarte pliki nie dają się skasować.

Poprawka po drodze: dyspozytor GEMDOS (`bdosmain.c`) tłumaczy uchwyty
≥ NUMSTD na `sft[]` **przed** wywołaniem funkcji — uchwyty H: (0x3F00+)
dawały EIHNDL w Fread/Fwrite/Fseek wywołanych przez program (Pexec działał,
bo woła `xread` bezpośrednio).  Teraz uchwyt H: przechodzi dalej.

**Okno (krok 4):** okno TOS istnieje dokładnie tak długo, jak program:
- program się skończył (agent zgłasza `done == seq`) → okno zamknięte,
  fokus wraca do pulpitu;
- użytkownik zamknął okno → program jest kończony: jeśli świat został
  wywłaszczony w trybie użytkownika z PC w TPA programu, PC ramki Timer C
  dostaje adres 3-słowowego stubu `Pterm0` (0x03F00780).  Dla GEMDOS to
  zwykłe Pterm0 programu; AES sprząta po programie GEM bez `appl_exit`
  (`sh_ldapp`).  Gdy program akurat czeka w AES/OS — próba w kolejnym slice.

Poprawka AES: po programie uruchomionym przez agenta `sh_ldapp` od razu
przestawiał „następną aplikację” na pulpit ROM (`set_default_desktop`),
więc agent nie wracał i drugi dwuklik dostawał „zajęte”.  Flaga
`back_to_agent` (tylko `MACHINE_ATOS_WINDOW`).

### Test HWTEST.TOS (system/hwtest.c, wyniki w 0x03F00700)

| | katalog z `TOS.CFG WRITE=1` | katalog bez `TOS.CFG` |
|---|---|---|
| Fcreate / Fwrite 40000 / Fclose | 0x3F00 / 40000 / 0 | **-36 EACCDN** |
| Fopen 0 + Fread + porównanie | 40000 B, 0 błędów | (brak pliku) |
| Fopen 2 + Fseek koniec + Fwrite 100 | 40000 / 100 | -36 |
| Frename, Dcreate, Fcreate w SUB, Fdelete, Ddelete | 0 / 0 / ok / 0 / 0 | -36 |
| plik na wolumenie ATOS po teście | `\TOS\HWTEST\OUT2.TXT` = **40 100 B** | brak |
| okno po zakończeniu programu | zamknięte, agent gotowy (`done=1`) | j.w. |

### Zamknięcie okna przez użytkownika (test: `WORLD.RUN` z drugą linią `CLOSE n`)

| program | co się dzieje | wynik |
|---|---|---|
| HWTEST.TOS w pętli (`LOOP.FLG`) | PC w TPA, tryb użytkownika → wstrzyknięte Pterm0 | program zakończony, agent wrócił (`done=1`), okno nie wraca |
| Kobold 3.5 (GEM, czeka w `evnt_multi`) | program nie wykonuje własnego kodu, bezpiecznie go nie przerwiemy | po 400 tickach **okno wraca**; użytkownik kończy program z jego menu, jak na prawdziwym ST |

Do zrobienia: łagodne zamykanie programów GEM (AP_TERM / WM_CLOSED
wysłane przez AES świata), okno zgody na zapis zamiast ręcznego `TOS.CFG`,
więcej niż jeden program naraz.
