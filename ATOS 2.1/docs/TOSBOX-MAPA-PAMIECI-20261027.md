# Mapa pamięci świata TOS (projekt)

Data: 2026-10-27. Dokument decyzyjny — zanim ruszy linker obrazu świata
i loader wątku. Wszystko poniżej opiera się na zmierzonych adresach, nie na
założeniach.

## 1. Co EmuTOS wymusza (nie do negocjacji)

| wymóg | gdzie w źródłach | konsekwencja |
|---|---|---|
| sysvary pod `0x400–0x800` | `tosvars.ld` (`_phystop=0x42e`, `_membot=0x432`, `_hz_200=0x4ba`, …) | świat **musi** je mieć pod tymi adresami; nie da się ich przenieść |
| basepage pod `0x800` | `<bdosdefs.h>`, `membot = _end_os_stram` | pierwsze 32 KB niskiego RAM to „obszar OS" świata |
| `.low_stram` w `0x0–0x8000` | `emutos.ld` + `ASSERT(__low_stram_end <= 0x8000)` | gdy linker wykryje wyjście poza 32 KB, **build pada** |
| `phystop` = rozłączny koniec ST-RAM | `memory.S` (`CONF_STRAM_SIZE`), `getmpb()` | pamięć świata liczy się jak w EmuTOS, inaczej `ffit()` wariuje (już nas to kosztowało panikę) |
| wektory CPU pod `0x0–0x3FF`, VBR = 0 | `vecs_init`, `_int_*` | świat potrzebuje **własnej strony 0** |

Wniosek: strona 0 i niski obszar OS nie mogą „należeć do obu" — trzeba je
**przełączać**, tak jak robi to persona.

## 2. Co ATOS zajmuje dziś (zmierzone)

| zakres | co | źródło |
|---|---|---|
| `0x000000–0x0007FF` | strona 0 ATOS: wektory + sysvary + stan persony | `kernel_exception`, `tos_*` |
| `0x000800–0x01FFFF` | bufory BIOS-u i dane startowe (`g_system` pod `0x21E0` w BIOS-ie) | `loader/tos.c` (komentarz), `boot/` |
| `0x020000–0x086710` | **obraz jądra ATOS** (KERNEL.SYS, 235 952 B) | `linker/kernel-sys.ld`: `. = 0x00020000`, `__image_memory_end = 0x086710` |
| `0x086710`+ (ST) | sterta jądra (`kmem_init(…, &__image_memory_end)`) | `system/kernel_main.c:409` |
| `0x01000000`+ (TT) | TT-RAM: sterta jądra + (od dziś) obraz świata | `kmem_init`, `world.c` |
| `0x03F00000` | tablica hosta świata (2 KB zarezerwowane) | `system/world.c` |
| `0x03000000` | obraz świata (ładowany przez `kfat_load_path`) | `system/world.c` |

## 3. Proponowana mapa świata

Profil docelowy: 4 MB ST + 64 MB TT (TF536).

| adres | rozmiar | co | właściciel |
|---|---|---|---|
| `0x000000–0x0007FF` | 2 KB | strona 0: wektory CPU + sysvary TOS | **przełączane** (świat ↔ ATOS) |
| `0x000800–0x007FFF` | 30 KB | niski obszar OS świata: basepage, `.low_stram` BSS | **świat** (rezerwacja) |
| `0x008000–0x01FFFF` | 96 KB | wolne / bufory ATOS-a (do potwierdzenia) | ATOS |
| `0x020000–0x08670F` | 550 KB | obraz jądra ATOS | ATOS |
| `0x086710–0x1FFFFF` | ~1.5 MB | sterta ATOS (ST) | ATOS |
| `0x200000–0x3FFFFF` | 2 MB | **pula ST świata**: ekran, DMA, `Mxalloc(…,0)`, programy TOS | świat |
| `0x03000000–0x03EFFFFF` | 15 MB | obraz świata: `.text/.rodata/.data/.bss` | świat |
| `0x03F00000–0x03F007FF` | 2 KB | tablica hosta | ATOS (zapis), świat (odczyt) |
| `0x03F00800–0x043FFFFF` | ~5 MB | **pula TT świata** (alt-RAM EmuTOS) | świat |
| reszta TT | — | sterta ATOS | ATOS |

Uwaga do `0x200000`: dziś ATOS ma tam stertę. Rezerwacja 2 MB (połowa ST-RAM)
na pulę świata jest wykonalna dopiero po ograniczeniu sterty jądra —
alternatywa: 1 MB (`0x300000–0x3FFFFF`) na start.

## 4. Co musi się przełączać przy zmianie kontekstu

1. **strona 0** (`0x0–0x7FF`, 2 KB) — kopiowana w obie strony; mechanizm
   `tos_async_park`/`tos_async_pump` z persony już to robi dla programów TOS.
2. **VBR** — świat chce `VBR=0` (swoje wektory w swojej stronie 0); ATOS ma
   własne wektory w tej samej stronie, więc przy powrocie VBR też wraca.
3. **SR / stos** — świat dostaje własny stos supervisora w swojej puli TT.
4. **`pending_ticks`** — ISR ATOS-a tylko liczy; świat konsumuje na wznowieniu
   (już zaimplementowane po stronie świata: `atos_ticks_consume`).

Niski obszar `0x800–0x7FFF` **nie** jest przełączany — jest na stałe świata,
bo ATOS go nie używa (kernel startuje od `0x20000`). To trzeba tylko
udokumentować i pilnować, żeby ATOS nic tam nie zaalokował.

## 5. Konsekwencje dla linkera obrazu świata

Obraz trzeba zlinkować **dwuczęściowo**:

- `.low_stram` (BSS poniżej 32 KB) i sysvary → niski RAM (`0x2140` jak dziś),
- `.text/.rodata/.data/.bss` → TT-RAM (`0x03000000`).

Dziś `emutos.ld` ma jedno `REGION_RAM = stram` i jedno `.text`. Potrzebne są
dwie sekcje wyjściowe z różnymi `>region` i zachowanym `ASSERT` na
`__low_stram_end <= 0x8000`.

## 6. Decyzje (2026-10-27)

1. **Pula ST świata: 2 MB.**
2. **`0x800–0x7FFF`: TAK, ale sprawdzone i skorygowane.** Pomiar wykazał, że
   BIOS trzyma swoje zmienne w `0x800–0x3E60` (`.data` 0x800 + `.bss` 0x810
   + 0x3650), więc pierwotny plan „od 0x800" **wymazałby stan ATOS-a**.
   Zrobione:
   - RAM BIOS-u przesunięty z `0x400` na **`0x800`** (`linker/mste-rom.ld`,
     `linker/st-rom.ld`) → BIOS zajmuje `0x800–0x3E60`, a strona 0
     (`0x0–0x7FF`) jest wolna do przełączania,
   - świat linkuje `.low_stram` od **`0x4000`** (`emutos.ld`,
     `-DMACHINE_ATOS_THREAD`), więc jego niski obszar to `0x4000–0x5940`,
   - loader zeruje **`0x4000–0x8000`** i nigdy `0x800–0x4000`.
   ATOS po tych zmianach bootuje tak samo (zrzut identyczny jak przed zmianą).
3. **Przełączanie tylko z Timer C** (jak persona). Przyciski/klik w okno nie
   przełączają kontekstu.
4. **TT-RAM: w naszej konfiguracji zawsze 4–64 MB. Brak TT-RAM = odmowa
   startu świata.** Wdrożone: próg `< 4 MB` ustawia `g_world_load_reason = 8`
   i loader nie rusza obrazu (ATOS działa dalej).

### 6b. Wdrożenie decyzji (zmierzone)

```
tt_bytes = 0x04000000 (64 MB)   reason = 0   stage = 3
ST pula świata : base = 0x0008D100  size = 0x00200000  (2 MB, dokładnie)
obraz świata   : base = 0x03000800  size = 0x0003FC9E  entry = 0x03000830
```

Pula ST jest **alokowana z allocatora jądra** (`kmem_alloc(2 MB, 256,
KMEM_OWNER_KERNEL)`), nie z zaszytego zakresu — dzięki temu nie koliduje ze
stertą ATOS-a. Uwaga: `pool_alloc()` odrzuca `owner == 0` („`if(!bytes||!owner)
return 0`"), co kosztowało jedną iterację — stąd `KMEM_OWNER_KERNEL`.

## 6a. Stan wdrożenia (2026-10-27)

Zrobione i sprawdzone:

1. **Linker dwuczęściowy** (`-DMACHINE_ATOS_THREAD` w `emutos.ld`): nowy region
   `worldtt : ORIGIN = 0x03000000` i aliasy `REGION_READ_ONLY`/`_READ_WRITE`
   wskazują na TT. Mapy pokazują dokładnie to, co zakłada projekt:

   | sekcja | adres |
   |---|---|
   | `.first_stram` (sysvary) | `0x00000000` |
   | `.low_stram` | `0x00000800` (do `0x1940`) |
   | `.stack` | `0x03000000` |
   | `.text` | `0x03000800` |
   | `.bss` | `0x0304049E` |

   `__low_stram_end = 0x1940` (mieści się w limicie 32 KB), `__end_os_stram =
   0x1940` (czyli `membot` świata).

2. **Loader w jądrze** (`system/world.c`): ładuje plik przez `kfat_load_path`
   do TT-RAM, zeruje okno niskiego BSS (`0x800–0x8000`), czyta `entry`
   z nagłówka i wypełnia tablicę hosta. Zmierzone w żywym ATOS-ie:
   `stage=3`, `entry=0x03000830`, tablica: `version=2`, ekran 32 000 B,
   `tt_base=0x03000800`.

3. **Adres docelowy bierze się z nagłówka obrazu** (decyzja: offset z
   nagłówka jako źródło prawdy, nie stała w loaderze). Nagłówek OS EmuTOS
   (`bios/startup.S`, `_os_header`) ma 28 B: `+0` BRA, `+2` wersja,
   `+4` `reseth` = **entry**, `+8` `os_beg` = **adres docelowy**, `+12`
   `os_end`. Loader ładuje plik do bufora, czyta `os_beg`/`reseth` i **dopiero
   po walidacji** kopiuje obraz pod `os_beg`.

**Ochrona systemu (bo nie każdy plik jest poprawnym obrazem):** nic nie jest
kopiowane ani zerowane, dopóki nie przejdą wszystkie warunki; każde odrzucenie
zostawia kod w `g_world_load_reason`:

| kod | warunek |
|---|---|
| 1 | plik nie istnieje / nie da się wczytać |
| 2 | plik mniejszy niż 32 B (nie ma nagłówka) |
| 3 | `os_beg` poza oknem świata (`0x03000000–0x03F00000`) lub nieparzysty |
| 4 | `os_beg + rozmiar` wychodzi za okno |
| 5 | `os_end` poniżej bazy obrazu (sprzeczny nagłówek) |
| 6 | `entry` poza obrazem lub nieparzysty |

Zmierzone:

- **obraz poprawny**: `stage=3`, `reason=0`, `entry=0x03000830`,
  `size=261278`, pod `0x03000800` leży `60 2e 02 06 03 00 08 30 03 00 08 00`
  (BRA, wersja, entry, base) — czyli obraz trafił dokładnie tam, gdzie mówi
  jego własny nagłówek;
- **obraz zepsuty** (4096 losowych bajtów jako `WORLD.IMG`): `stage=2`,
  `reason=3`, `tt_size=0`, a ATOS **dalej działa** (zrzut pulpitu/shell po
  odrzuceniu: `atos2-tools/shots/rom/atos-after-bad-image.png`).

## 7. Kolejność wdrożenia

1. Zdecydować punkty z §6.
2. Zmienić linker obrazu świata (dwie sekcje: niski RAM + TT).
3. Loader: kopiowanie obrazu w **dwóch** kawałkach (niski + TT).
4. Skok: strona 0 + VBR + stos, powrót przez ten sam mechanizm co persona.
5. Timer C: `pending_ticks` → konsumpcja w wątku.
6. Okno: `host->screen` = powierzchnia okna WM, `flush()` = odświeżenie okna.


## 8. Skok do świata — stan (2026-10-27)

`world_enter()` (`system/world.c` + `system/world_jump.S`) jest podpięte pod
znacznik pliku `\SYSTEM\WORLD.GO`, żeby nie psuć normalnego bootu ATOS-a:

- kopiuje stronę 0 ATOS-a (2 KB) do `atos_page0`,
- ustawia `SR=0x2700`, stos = szczyt obrazu świata w TT,
- skacze na `entry` (0x03000830).

**Pomiar:** przejęcie **następuje** (ATOS przestaje odpowiadać, `hz_200`
staje), ale świat **pada natychmiast** — bufor ekranu pozostaje pusty,
emulator nie odpowiada na `screenshot`. Czyli skok działa, ale pierwsze
instrukcje świata nie przechodzą.

**Kolejne pomiary i poprawki:**

1. breakpoint na `0x03000830` **trafia** — świat zaczyna wykonywać swój kod
   (`bra.w` do `0x0300084E`), czyli skok i przejęcie działają;
2. poprawka: `SR=0x2000` zamiast `0x2700` przy skoku — z zamaskowanymi
   przerwaniami maszyna `stop`-owała na zawsze;
3. obraz świata musi być **RAM-TOS** (`-DTARGET_PRG`), nie ROM: build ROM
   lądował w pętli BIOS-u (`PC=0x00E00208`);
4. poprawka: **strona 0 przed skokiem** dostaje pułapkę (wszystkie wektory →
   `bra.s *` pod `0x3F00`), bo dotąd błąd w pierwszych instrukcjach świata
   obsługiwał handler ATOS-a i znikał w pętli BIOS-u.

**Stan po tych poprawkach:** świat nadal nie dochodzi do swojej warstwy
maszyny (`boot_stage = 0`), a CPU zatrzymuje się w `stop #0x2700` wewnątrz
obrazu jądra (`PC=0x0002067C`, `USP=0x0117C8F4`). Czyli maszyna jest
zatrzymana, a nie „cicho psuta".

**Następny krok:** przejście krok po kroku pierwszych ~40 instrukcji świata
(technika breakpointu na `0x03000830` jest sprawdzona) i porównanie tego, co
świat dostaje, z tym, czego oczekuje.


## 9. Gdzie dokładnie pada świat (2026-10-27, pomiary)

Breadcrumbs w kodzie świata (`-DMACHINE_ATOS_THREAD`, zapisy do `0x3F10-0x3F17`
w rezerwie niskiego obszaru):

| adres | znacznik | co oznacza |
|---|---|---|
| `0x3F10` | `0xA711` | `atos_machine_detect()` wszedł |
| `0x3F12` | `0xA712` | `atos_screen_init_mode()` wszedł |
| `0x3F14` | `0xA713` | `atos_screen_init_address()` wszedł |
| `0x3F16` | `0xA714` | `biosmain()` wszedł |

**Pomiar po skoku: wszystkie zera, `boot_stage = 0`.** Czyli świat pada
w **asemblerowym starcie** (`_boot`), zanim wykona się jakikolwiek kod C.

Z disasemblacji `_boot` (adresy w obrazie): `lea _stktop,sp` (0x3000800),
wektory 0x10/0x2c, `VBR=0`, wyłączenie MMU (`PMOVE` z `zero`), test
`resvalid` (w ATOS-ie 0, więc bez skoku), kopia `0x400→0x800`,
`phystop/memvalid/memctrl`… — to wszystko jest jeszcze przed C.

**Następny krok:** przejść `_boot` od `0x3000942` krokowo w debuggerze
(technika breakpointu na `0x03000830` jest sprawdzona) albo zawęzić przez
wyłączanie funkcji startowych (`CONF_WITH_RESET`, cartridge) i patrzeć, kiedy
breadcrumb `0x3F16` zacznie się pojawiać.


## 10. Naprawiony błąd loadera: kopia na siebie (2026-10-27)

Debugger pokazał, że jądro **padało we własnym loaderze**, a nie świat:

```
55096: moveb %a0@(0,%d2:l),%a0@(0,%d0:l)   ; staging 0x03000000 -> base 0x03000800
```

Kopia „na siebie" z zakładką `+0x800` (dst > src, kopiowanie w przód) —
klasyczne nakładanie zakresów. Poprawka: loader czyta plik **dwa razy** —
najpierw 32-bajtowy nagłówek (`kfat_read_path_at` offset 0), waliduje
`os_beg`, potem wczytuje cały obraz **wprost pod `base`**. Bufor stagingowy
zniknął całkowicie.

Zmierzone po poprawce: `reason=0`, `stage=3`, `entry=0x03000830` — loader
działa i nic nie pada po stronie jądra.

**Co zostało:** po skoku breadcrumbs w świecie nadal są zerami
(`machine_detect`, `biosmain` nie wchodzą), `boot_stage = 0` — czyli świat
pada w swoim **asemblerowym** starcie. Następny krok bez zmian: krokowe
przejście pierwszych instrukcji od `0x0300084E` (technika breakpointu na
`0x03000830` jest sprawdzona).


## 11. Dwa błędy w przejęciu maszyny (naprawione) i co dalej

1. **Zapis wektorów od `0x0`** — na Atari pierwsze dwa longi (`0x0–0x7`) są
   zmapowane na ROM, więc zapis tam kończy się bus errorem (dlatego tablica
   wektorów TOS-u zaczyna się od `0x8`). Poprawka: pętla startuje od
   `vec[2]`. Zmierzone przed: `kernel_fault pc=0x54E4C`, `a0=4`; po: brak
   faultu (`pc=0`, `vector=0`).
2. **Przerwania w trakcie przepisywania tablicy wektorów** — pętla biegła z
   `SR=0x2500`, więc przerwanie mogło trafić w wpół zapisany wektor.
   Poprawka: `move.w #0x2700,%sr` na czas pętli.

**Stan po poprawkach:** jądro nie pada, a pułapka `0x3F00` **przechwytuje**
wyjątek świata. Ramka wyjątku (`ISP=0x3FECFC`):

```
24 00 | 00 00 3F 00 | ... | 20 00 | 00 05 50 AC ...
```

czyli CPU zgłasza wyjątek **podczas wykonywania samej pułapki** (`PC=0x3F00`)
z adresem dostępu `0x3F00` — wygląda na to, że **ten adres nie jest
wykonywalny** w tej konfiguracji (albo wyjątek jest zagnieżdżony).

**Następny krok:** przenieść pułapkę z `0x3F00` w miejsce, które na pewno jest
kodem (np. do zapasowego obszaru obrazu świata w TT, `0x03001000`) i sprawdzić,
czy wyjątek znika; równolegle sprawdzić, co dokładnie leży pod `0x3F00`
w mapie ATOS-a (czy nie ma tam okna sprzętowego).


## 12. Pułapka v2: samo `jsr` do świata (2026-10-27)

Pułapka przeniesiona z `0x3F00` (nie-wykonywalne) do **kodu jądra**
(`world_trap`), maskuje przerwania i zapisuje tylko **pierwszą** ramkę.
Dodatkowo obejmuje wyłącznie wektory wyjątków (2–31), bo wcześniejsza wersja
łapała też IRQ — pierwsza „ramka" okazała się przerwaniem, nie błędem.

Zmierzone (`world_trap_frame`, adresy z `nm` tego samego builda):

```
loader: reason=0 stage=3 entry=0x03000830
trap_seen = 1
ramka: SP=0x3FED04  SR=0x2000  PC=0x000550A8
```

`0x550A8`/`0x550AC` to w `world_jump`:

```
550aa: movea.l %a0,%a0
550ac: jsr     (%a0)      ← skok do świata
550ae: bra.s   550ae      ← pętla (osiągalna tylko po powrocie)
```

Czyli wyjątek powstaje **na samym skoku** (`jsr`), a nie w kodzie świata.
To zwęża problem do ostatniej instrukcji przejęcia: argumenty `world_jump`
(entry `0x03000830`, stack `0x0303FFD4` — oba widoczne na stosie jądra)
i samo `jsr`.

**Następny krok:** sprawdzić w debuggerze stan tuż przed `jsr` (A0/A1, SR, SP)
i typ wyjątku (adres błędu w ramce), a potem — jeśli to address error —
poprawić argumenty `world_jump`.


## 13. Wyjątek na samym `jsr` do TT-RAM (2026-10-27)

Po usunięciu przełączania stosu (świat i tak ustawia własny `lea _stktop,sp`)
ramka pułapki pokazuje:

```
SP=0x3FED04   SR=0x2000   PC=0x000550A4
```

a `world_jump` to teraz:

```
5509c: move.l 4(sp),a0        ; entry = 0x03000830
550a0: move.w #0x2000,sr
550a4: jsr (a0)               ; ← TU powstaje wyjątek
550a6: bras 550a6
```

Czyli **`jsr` pod adres 0x03000830 (TT-RAM, parzysty) kończy się wyjątkiem**,
a kod świata nie wykonuje się w ogóle (breadcrumbs zera, `boot_stage=0`).

**Dwie hipotezy do rozstrzygnięcia (kolejna sesja):**

1. **TT-RAM nie jest wykonywalny** w stanie, w jakim maszynę zostawia ATOS
   (BIOS mógł włączyć PMMU dla ścieżki bootu ROM — `boot/mmu_boot.c`).
   Test: kazać pułapce leżeć pod adresem w TT i wywołać wyjątek — jeśli
   wykonywanie z TT też faultuje, hipoteza potwierdzona.
2. Sam mechanizm `jsr` jest w porządku, a problem jest w stanie stosu/kontekstu
   w chwili skoku. Test: `jsr` do adresu w **kodzie jądra** (`world_trap`)
   zamiast do świata — jeśli zadziała, mechanizm jest dobry.

**Wniosek na teraz:** przejęcie maszyny dochodzi do ostatniej instrukcji
(`jsr`), a świat nie wykonuje ani jednej instrukcji. Wszystko przed skokiem
(loader, tablica, strona 0, wektory) jest sprawdzone i działa.


## 14. Świat działa jako wątek — i co go blokuje (2026-10-27)

Po poprawce z maską przerwań przy skoku świat **wykonuje swój kod**:

| czas | `boot_stage` | co to znaczy |
|---|---|---|
| 10 s | 0 | jeszcze przed przejęciem |
| 25 s | **2** | `atos_screen_init_mode()` wykonany |
| 45 s | **3** | `atos_screen_init_address()` wykonany |

Dodatkowo znaleziony i naprawiony błąd: nasza gałąź `MACHINE_ATOS` w
`screen_init_mode` **nie instalowała `VEC_VBL`/`VEC_HBL`** (prawdziwa wersja to
robi), więc świat stawał tuż po niej, w pętli `vsync` (`boot_stage` stał na 2).

**Co blokuje dalszy ruch:** `_hz_200 = 0`, `ticks_taken = 0`, a CPU siedzi w
`stop #0x2300` — świat czeka na pionowy blank, którego **nie ma**: przy
aktywnej karcie ATOS-a (VOFA) żaden VBL ST nie dochodzi do CPU (zmierzone).

Zrobione w tę stronę (gotowe, ale jeszcze nieużywane):
- tablica hosta ma pole `consume_ticks` (świat publikuje `atos_ticks_consume`),
- ISR Timer C ATOS-a woła `world_tick_isr()`: `pending_ticks++` → `consume_ticks()`.

**Dlaczego nie działa:** świat zbudowany z **pełnym wsparciem Atari** sam
robi `mfp_init()` i instaluje własne handlery Timer C/VBL — więc przejmuje MFP
i ISR ATOS-a przestaje być wołany. Potrzebny jest build pośredni: tyle wsparcia
Atari, żeby wystartował, ale **bez** przejmowania MFP/VBL/IKBD — wtedy zegar
przychodzi z ATOS-a przez `pending_ticks`.


## 15. Przegląd z 28.10 — co naprawione, co zmierzone (P1)

Wdrożone z listy przeglądu:

| # | problem | stan |
|---|---|---|
| 1 | `SR=0x2700` tylko w drzewie roboczym | **commit `3f80b34`** — repo odtwarza działające przejście |
| 2 | `membot = _end_os_stram` → świat widzi jądro jako wolne | **naprawione** w `biosmem.c` (`MACHINE_ATOS`): `membot = st_base`, `memtop = st_base + st_size` |
| 3 | obraz i tablica w stercie TT jądra | **naprawione**: `kmem_init` kończy pulę TT na `0x03000000` — okno świata jest zarezerwowane z konstrukcji |
| 4 | próg 4 MB nie pasuje do stałych adresów | **naprawione**: wymagane `WORLD_TT_REQUIRED` ≈ 47,5 MB (okno musi realnie pokrywać `0x03F00800`); mniejsze konfiguracje = odmowa |
| 5 | `frclock` rosło dopiero po `vblsem` | **naprawione**: `++frclock` **przed** testem semafora (jak w `int_vbl`), inaczej `vsync()` nie kończy się nigdy |
| 6 | `consume_ticks` nie zerowane, tick bez kontraktu | **naprawione**: zerowane w `world_table_build`, `world_tick_isr` sprawdza `g_world_running` (ustawiane tylko w `world_enter`) |

**Nowy, zmierzony fakt (potwierdza uwagę o własności pamięci):**

- bez markera `\SYSTEM\WORLD.GO`: `reason=0 stage=3 entry=0x3000830 tt_bytes=0x4000000` ✓
- z markerem (świat przejmuje maszynę): te **same** zmienne jądra czytają **zera**

Czyli świat nadal **zeruje pamięć poza swoją pulą** (zmienne jądra pod `0x7ECxx`),
mimo `membot = st_base`. To jest teraz główny trop: trzeba znaleźć, kto pisze
w `0x7E000–0x80000` (kandydaci: test pamięci `meminit`, czyszczenie ekranu pod
`v_bas_ad`, `Mxalloc`), bo dopóki świat dotyka pamięci jądra, żadna izolacja
nie jest prawdziwa.


## 16. Bufor ekranu w puli świata + korekta wcześniejszego wniosku

**Naprawione:** bufor ekranu świata leżał w BSS **jądra** (`0x7ED00`), czyli
świat pisał i czyścił 32 KB pamięci jądra. Teraz ekran jest w **puli ST
świata**: `screen = st_pool + 0`, a `membot = st_pool + 0x8000`, więc świat nie
odda własnego framebuffera jako wolnej pamięci. Zmierzone: `screen = 0x85500`
(w puli), `boot_stage = 3` nadal osiągane.

**Korekta wcześniejszego odczytu (ważna):** twierdziłem, że „świat zeruje
pamięć jądra". Test ze znacznikiem `0x5A5A` w `0x7E000–0x80000` **przed skokiem**
pokazał, że po 20 s wzorzec jest **nietknięty** — świat *nie* czyści tej
pamięci. Wcześniejsze zera w diagnostyce (`stage/entry/tt_bytes`) nie są więc
skutkiem czyszczenia.

**Otwarta sprzeczność do wyjaśnienia:** te same zmienne czytają `3/0x3000830`
bez markera, a `0/0` po przejęciu, mimo że obszar nie jest nadpisywany.
Najbardziej prawdopodobne: `world_load()` jest wołany **drugi raz** (hook po
starcie pulpitu) i zeruje `stage/reason/entry` na wejściu, po czym kończy się
wcześniej. Do sprawdzenia licznikiem wywołań, nie kolejną hipotezą.


## 17. Sprostowanie: świat JEDNAK czyści `0x7E000–0x80000`

Poprzednia „korekta" (§16) była **błędna i wycofuję ją**. Test kontrolny był
wadliwy: w przebiegu, w którym wzorzec `0x5A5A` przetrwał, `boot_stage = 0` —
świat **wcale nie wystartował**, więc nic nie mogło go nadpisać.

Powtórzone poprawnie (świat startuje, `boot_stage = 3`):

```
guard 0x7E000 po 20 s : 0000000000000000   ← wzorzec starty
world_load_calls      : 0                  ← licznik też wyzerowany
```

Czyli świat **zeruje cały ten obszar** w trakcie swojego startu, razem ze
zmiennymi jądra i licznikiem wywołań loadera. To dokładnie ten problem
własności pamięci, o którym pisał przegląd — tyle że objaw jest silniejszy,
niż zakładałem.

**Nie znaleziony jeszcze winowajca.** Kandydaci: czyszczenie `[0x800, membot)`
przy `biosmem` (membot = `0x8D500`, więc zakres obejmuje `0x7E000`), albo
inicjalizacja BSS w świecie. W świecie jest już włączane `ATOS_MEMSET_TRACE`
(`util/memset.S`) — następny krok to przebieg z tym śladem i odfiltrowanie
wywołań obejmujących `0x7E000`.


## 18. Ślad `memset`/`bzero` — wynik NEGATYWNY (2026-10-28)

Do `util/memset.S` dodany filtr (`ATOS_MEMSET_TRACE`): zapisuje **pierwsze**
wywołanie, którego bufor dotyka `0x70000–0x80000` (adres, wywołujący, rozmiar).
`bzero_nobuiltin` wchodzi do `memset`, więc ślad obejmuje oba.

Zmierzone po pełnym starcie świata (`boot_stage = 3`):

```
_memset_hit: dest=0x0 caller=0x0 size=0x0 count=0x0
```

**Czyli żadne `memset`/`bzero` nie dotyka tego obszaru.** Sprawdzone też zakresy,
jakie świat czyści w `memory.S`:

```
__low_stram_start = 0x4800   __low_stram_end = 0x5940
__bss             = 0x03040064   __ebss         = 0x0304DFC4
```

— oba poza `0x7E000`. Zatem winowajcą nie jest prymityw czyszczenia, tylko coś
innego (pętla inline w starcie albo mechanizm poza ścieżką C).

**Następny krok (tani i rozstrzygający):** kanarek zapisany w
`atos_machine_detect()` (pierwszy kod C świata) pod `0x7E000` — jeśli po
osiągnięciu `boot_stage = 3` zniknie, to wołający jest później (bdos/AES);
jeśli zniknie natychmiast — pisze go asemblerowy start.


## 19. Drabinka kanarków: czyszczenie jest PO `screen_init_address` (2026-10-28)

Trzy kanarki zapisywane kolejno przez kod C świata w obszarze, który znika:

| gdzie | adres | po starcie |
|---|---|---|
| `atos_machine_detect` | `0x7E000` | 0 |
| `atos_screen_init_mode` | `0x7E100` | 0 |
| `atos_screen_init_address` | `0x7E200` | 0 |

Wszystkie trzy zniknęły, a ostatni zapisuje `screen_init_address` — czyli
czyszczenie następuje **po** `boot_stage = 3`, w dalszej części startu świata
(bdos/AES/dysk/GEMDOS), a nie w asemblerowym starcie ani w `bios_init`.

Razem z §18 (brak trafień w `memset`/`bzero`) mamy dwa pewne fakty:

1. to nie `memset`/`bzero` (ślad pusty),
2. to nie asemblerowy start ani wczesny `bios_init` (kanarki znikają dopiero
   później).

**Następny krok:** kolejne kanarki dalej w starcie — koniec `bios_init`, inicj
GEMDOS (`bdos`), AES — żeby zamknąć przedział do jednej funkcji.


## 20. Rozszerzona drabinka: czyszczenie jest po `bmem_init` (2026-10-28)

Kolejne kanarki (wszystkie po starcie `boot_stage = 3`):

| gdzie | adres | wynik |
|---|---|---|
| `atos_screen_init_address` | `0x7E200` | 0 |
| `bmem_init` | `0x7E300` | 0 |
| wejście `bios_init` | `0x7E400` | 0 |

Wszystkie zniknęły — czyli czyszczenie następuje **po `bmem_init`**, dalej
w starcie (screen/pulpitu/AES), a nie w asemblerowym starcie ani w `bios_init`.

**Uwaga metodologiczna:** ten wynik nie odróżnia „jednego późnego czyszczenia"
od „wielu czyszczeń w trakcie startu" — każdy kanarek zapisany wcześniej zniknie
w obu przypadkach. Do rozstrzygnięcia potrzebny kanarek zapisany **bardzo
późno** (np. w AES, tuż przed pulpitem): jeśli przeżyje, czyszczenie jest
jednorazowe i wcześniejsze; jeśli zniknie — czyszczeń jest wiele.

**Następny krok:** kanarek w `aes_init`/`Gemdos()` + statyczne przeszukanie kodu
świata pod kątem ręcznych pętli czyszczących (bo `memset`/`bzero` są wykluczone
pomiarem z §18).


## 21. Zwężone do fazy GEMDOS (2026-10-28)

Kanarki w `biosmain` (wszystkie po starcie, `boot_stage = 3`):

| gdzie | adres | wynik |
|---|---|---|
| wejście `bios_init` | `0x7E400` | 0 |
| po `Drvmap()` | `0x7E500` | 0 |
| po `init_default_environment()` | `0x7E600` | 0 |

Kanarek z `0x7E600` jest zapisany **tuż przed `Gemdos()`** i też znika.
Czyli czyszczenie jest w fazie **GEMDOS** (albo później), a nie w `bios_init`.

To domyka bisection z §18–20: `memset`/`bzero` (ślad pusty) → asemblerowy start
(kanarki z `machine_detect`) → `bmem_init` → `bios_init` → `Drvmap` →
`init_default_environment` → **GEMDOS**.

**Następny krok:** kanarek na wejściu `Gemdos()` (`0x7E700`), a potem w
`dos_init`/inicializacji pamięci GEMDOS-u — tam trzeba szukać ręcznej pętli
(w `bdos`), bo `memset`/`bzero` są wykluczone pomiarem.


## 22. Sprostowanie §21: to NIE GEMDOS — kanarki 0x7E5xx-0x7E8xx nigdy nie zostały zapisane

§21 wyciągnął wniosek „czyszczenie jest w fazie GEMDOS" z kanarków
`0x7E500`/`0x7E600`. **Ten wniosek jest błędny i wycofuję go.**

Powód: świat **nie dochodzi** do `Drvmap()`/`init_default_environment()`/
`Gemdos()` — zatrzymuje się na `boot_stage = 3`, czyli w `bios_init`
(`screen_init_address`). Kanarki zapisywane w `biosmain` **po** `bios_init`
w ogóle nie zostały wykonane, więc ich zera znaczą „nie zapisano", a nie
„wymazano". Kanarki `0x7E700`/`0x7E800` (GEMDOS) są w tej samej sytuacji.

**Co wiadomo pewnie** (kanarki zapisane PRZED zatrzymaniem się świata):

| kanarek | kiedy zapisany | stan |
|---|---|---|
| `0x7E000` | `machine_detect` (pierwszy kod C) | wymazany |
| `0x7E100` | `screen_init_mode` | wymazany |
| `0x7E200` | `screen_init_address` | wymazany |
| `0x7E300` | `bmem_init` | wymazany |

Kolejność w `bios_init`: `machine_detect` → `bmem_init` → (`screen_init` →
`screen_init_mode` → `screen_init_address`). Wszystkie cztery są zapisane
i wszystkie wymazane — więc czyszczenie jest **po `bmem_init`**, w wąskim
oknie do `screen_init_address` (albo powtarza się cyklicznie).

**Następny krok:** kanarek zapisany w `screen_init_mode` a odczytany zaraz po
`screen_init_address` (dwa punkty w jednym przebiegu: zapis → sprawdzenie)
rozstrzygnie, czy czyszczenie jest między nimi, czy powtarzalne.


## 23. Weryfikacja analizy z 28.10: H1 OBALONA, czyszczenie tylko w ST (2026-10-28)

**Potwierdzone w kodzie:** kanarki `0x7E000–0x7E300` leżały w BSS jądra
(`__bss_start = 0x59C64`, `__bss_end = 0x7EC46`) i `kernel_entry` zeruje BSS
pętlą `clrb (%a0)+` (0x2002C). To prawda i to unieważnia moją bisekcję §18–§22
jako miarę „co pisze świat".

**Ale H1 (restart jądra po skoku) jest OBALONA pomiarem:**

| kontrola | adres | wynik |
|---|---|---|
| licznik startów jądra (TT) | `0x03F00404` | **1** — jądro wystartowało raz |
| kontrola TT pisana przez świat | `0x03F00400` | **`0xC0DEC0DE` — przeżyła** |
| kontrola niski ST | `0x3F18` | 0 |
| kontrola ST | `0x10000`, `0x40000`, `0x7E000` | 0 |
| `boot_stage` | TT `0x03F00040` | 3 |

Czyli: jądro się **nie** restartuje, TT **nie** jest czyszczone, a zerowane są
**wyłącznie adresy w ST-RAM** — i to przed `screen_init_address` (świat dalej
nie idzie).

**Naprawione po drodze:** `memconf` w `bios/memory.S` wchodził w ścieżkę ST/TT,
która **pisze kontroler pamięci `$ffff8001`** i sonduje RAM wzorcami co 128 KB.
Dla `MACHINE_ATOS` jest teraz pomijana (`atos_phystop()` z tablicy hosta).
Sama ta poprawka nie usunęła zerowania — czyli sondowanie nie było jedynym
piszącym.

**Następny krok:** okno jest już wąskie (`machine_detect` → `screen_init_address`,
czyli `machine_init`/`bmem_init`/`screen_init`). Kanarki na wejściu tych trzech
funkcji rozstrzygną, który z nich pisze w ST.


## 24. Drabinka poza BSS: czyszczenie jest PO `screen_init_address` (2026-10-28)

Kanarki przeniesione **poniżej jądra** (`0x10000–0x13000`, poza BSS
`0x59C64–0x7EC46`), po jednym na etap:

| etap | adres | po przebiegu |
|---|---|---|
| `machine_detect` | `0x10000` | 0 |
| `bmem_init` | `0x13000` | 0 |
| `screen_init_mode` | `0x11000` | 0 |
| `screen_init_address` | `0x12000` | 0 |
| kontrola TT | `0x03F00400` | **`C0DEC0DE`** |

Wszystkie cztery zniknęły, a TT przeżyło ⇒ czyszczenie jest **po
`screen_init_address`** (i dotyczy całego ST, nie TT).

**Ważne sprostowanie założenia:** `boot_stage = 3` NIE znaczy „świat stoi
w `screen_init_address`" — ten licznik nie jest później aktualizowany, więc
świat wykonuje dalsze kroki `bios_init` i tam następuje czyszczenie.

**Filtr `memset` poprawiony** (przecięcie zakresu, nie sam `dest`) i przebieg
powtórzony: `_memset_hit` nadal pusty ⇒ to **nie** `memset` ani `bzero`.

**Wniosek metodologiczny:** dalsze kanarki nie wskażą sprawcy, bo nie ma jak
odróżnić „nie zapisano" od „zapisano i wymazano" bez obserwacji zapisu.
Właściwym narzędziem jest **izolacja PMMU** z analizy z 28.10: prywatne
drzewo tłumaczenia dla świata sprawi, że każdy zapis poza jego pulę skończy
się bus errorem **z dokładnym PC** — czyli wskaże sprawcę i jednocześnie
naprawi własność pamięci.


## 25. KLUCZOWE: świat NIE MOŻE pisać w niski ST — wszystkie kanarki były fikcją

Eksperyment z **definitywnym zatrzymaniem** (`ATOS_STOP_AFTER_MACHINE_DETECT`:
świat staje na końcu `atos_machine_detect`, `boot_stage = 1`):

| adres | zapisany | odczyt |
|---|---|---|
| `0x01000` | `0xC5DE` | **0** |
| `0x08000` | `0xC6DE` | `0x4153` („AS" — dane świata, nie mój zapis) |
| `0x10000` | `0xC0DE` | **0** |
| `0x18000` | `0xC7DE` | **0** |
| `0x1C000` | `0xC8DE` | **0** |
| `0x1F000` | `0xC9DE` | **0** |
| TT `0x03F00400` | `0xC0DEC0DE` | **`C0DEC0DE` ✓** |

Czyli: **zapisy świata w ST pod jądrem w ogóle nie docierają**, a TT działa.
Świat stoi (halt w `machine_detect`), więc nikt tego nie „wymywa" — zapis
po prostu nie ląduje tam, gdzie myślę.

**To unieważnia CAŁĄ bisekcję §19–§24 jako miarę czyszczenia:** kanarki w ST
były zerowe nie dlatego, że ktoś je czyścił, ale dlatego, że ich zapis nie
trafiał pod wskazany adres. Hipoteza „świat czyści pamięć ATOS-a" **nie jest
udowodniona** — nie ma dowodu, że świat cokolwiek tam pisze.

**Nowe, właściwe pytanie:** dlaczego zapis do niskiego ST-RAM z kodu świata
nie ląduje? Kandydaci: stan PMMU po `PMOVE` świata (Hatari z `--mmu on`),
przestrzeń adresowa 24/32-bit, albo mapowanie ST/TT w tej konfiguracji.
To jest dokładnie ten obszar, który analiza z 28.10 wskazuje jako następny
(izolacja przez PMMU) — tyle że teraz wiemy, że problem jest **w widoczności
zapisów**, a nie w „braku izolacji".


## 26. Sonda PMMU z kodu świata zawiesza świat (2026-10-28)

Próba odczytania `TC`/`TT0`/`TT1` **z kodu świata** (`util/atos_pmstate.S`,
surowe opkody 68030 + `PMOVE`) kończy się brakiem odpowiedzi emulatora
(`boot_stage = None`, wszystkie pola 0) — czyli świat dostaje wyjątek na
`PMOVE` i nie dochodzi do swojego haltu.

To jest wynik negatywny, ale pouczający: **świat nie potrafi wykonać
`PMOVE`** w tej konfiguracji (build dla 68000, `PMOVE` na 68030 wymaga
obsługi PMMU; bez niej = line-F). Sonda zostaje w kodzie pod
`ATOS_PMSTATE_PROBE` (domyślnie wyłączona), żeby nie psuć buildów.

**Wniosek:** pytanie „dlaczego zapisy świata w niski ST nie docierają" trzeba
rozstrzygnąć z **drugiej strony** — z kodu ATOS-a (jądro też da się zbudować
z plikiem `.cpu 68030`), a nie z kodu świata.

## 27. Stan po sesji: co jest pewne

| fakt | dowód |
|---|---|
| jądro startuje **raz** (brak restartu po skoku) | licznik w TT `0x03F00404` = 1 |
| TT nie jest czyszczone | kontrola `0x03F00400` = `C0DEC0DE` |
| zapisy świata w niski ST **nie docierają** | 6 adresów `0x1000–0x1F000` = 0 przy halcie w `machine_detect` |
| to nie `memset`/`bzero` | ślad z filtrem przecięcia zakresu pusty |
| świat wykonuje swój kod C | `boot_stage` 1 → 2 → 3 |
| świat nie może wykonać `PMOVE` | §26 |
| „świat czyści pamięć ATOS-a" | **NIEUDOWODNIONE** — kanarki nie były zapisywane tam, gdzie myślałem |


## 28. Sonda z 28.10: świat ŻYJE — i moje „zapisy nie docierają" było artefaktem

Przebieg `work/probe_mmuconf.py work/world-probe.img` (obraz zbudowany z
obecnym `memory.S`, bez `--mmu on`):

```
boot_stage 0x3F00040   = 3
TT control 0x3F00400   = c0dec0de   ✓ przeżyło
world marks 0x3F10     = a711 a712 a713 a714   ✓ WSZYSTKIE cztery etapy
ST canary 0x10000      = c0de        ✓ ZAPIS DOTARŁ
dane/PC                = SR=2300, VBR=0, CACR=0x3111, PC=0x0300aa34 (obraz świata)
$ffff8001 config       = 2 zapisy, oba z PC=0xe0010c / 0xe00198 (BIOS ROM, nie świat)
world I/O writes       = fffffa11:4402 (MFP), ffff8606:73 (DMA), fffffc02:17 (IKBD), ...
trace                  = 11045 linii, 10708 z PC w obrazie świata
```

**Wnioski:**

1. **Sprostowanie §25:** zapisy świata w niski ST **docierają** (`0x10000 = c0de`).
   Poprzedni wynik (wszystkie kanarki = 0) był artefaktem **flagi `--mmu on`**,
   którą sam dodałem do przebiegów. Bez niej świat pisze normalnie. Wszystkie
   przebiegi §23–§25 miały tę flagę, więc ich wyniki są **nieważne**.
2. Świat dochodzi do **`biosmain`** (`a714`) i dalej — czyli nie stoi na
   `screen_init_address`, jak zakładałem.
3. Świat **przejął sprzęt**: pisze do MFP (`fffffa11`), IKBD (`fffffc02`)
   i DMA (`ffff8606`) — dokładnie tryb pełnoekranowy opisany w analizie
   z 28.10, a nie tryb okna.
4. `$ffff8001` (kontroler pamięci) jest zapisywany **tylko z BIOS-u**, nie
   ze świata — poprawka `memconf` działa.

**Praktyczny wniosek dla kolejnych przebiegów:** NIE używać `--mmu on`
z obecnym światem (jego start wyłącza PMMU przez `PMOVE`, a emulacja MMU
w Hatari zmienia wtedy zachowanie zapisów). Flaga będzie potrzebna dopiero
przy właściwej izolacji PMMU.


## 29. Obrazy testowe bez zajmowania miejsca (2026-10-28)

Powód: `work/` zebrał 34 obrazy po 768 MB (6 GB), bo każdy eksperyment robił
własną kopię. Na APFS `cp -c` **klonuje** plik (copy-on-write), więc nowy obraz
testowy kosztuje ~1 MB, dopóki się w niego nie pisze.

Nowe narzędzie: `tools/make-test-image.sh`

```
tools/make-test-image.sh NAME [--kernel F] [--world F] [--marker] [--force] [--base F]
```

- klonuje `work/atos-v10-clean.img` (albo `--base`),
- instaluje `build/system/KERNEL.SYS`,
- opcjonalnie `\SYSTEM\WORLD.IMG` z `--world` i znacznik `\SYSTEM\WORLD.GO`
  z `--marker`,
- nie nadpisuje istniejącego obrazu bez `--force`.

**Sprawdzone:** `tools/make-test-image.sh demo` → obraz 1,1 MB (nie 768 MB),
ATOS bootuje z niego normalnie (zrzut `atos2-tools/shots/rom/clone-boot.png`).

Sprzątanie z 28.10: usunięto 32 obrazy testowe (5,3 GB) i drzewa w `/tmp`
(450 MB). Zostały: baza `atos-v10-clean.img` i kopia
`ATOS_AKTUALNY-backup-20261012.img`.
