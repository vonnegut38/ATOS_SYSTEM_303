# TOS w oknie — port EmuTOS do ATOS (plan, 2026-10-25)

## 0. MODEL OBOWIĄZUJĄCY (po recenzji 2026-10-25)

**„Świat TOS" = EmuTOS zbudowany ze źródeł z `MACHINE_ATOS`, bez kodu sprzętu,
uruchomiony jako osobny wątek ATOS z własną stroną 0x000–0x800 i własnym VBR.**

Powód: EmuTOS woła się sam przez trapy **wszędzie** — VDI przez #13/#14 i #1
(`Mxalloc` w `v_opnvwk`), AES i BDOS przez wszystkie cztery. Programy TOS też
muszą trafiać trapami w EmuTOS, a nie w personę. Nadpisywanie bindów
(`biosbind.h`/`xbiosbind.h`) leczy tylko objaw: przy AES/BDOS trzeba by
podmienić praktycznie każdą funkcję systemową, a i tak potrzebny jest kontekst,
w którym wektory i strona 0x000–0x800 należą do EmuTOS.

W świecie trapy działają natywnie i **żadnych bindów się nie nadpisuje**.
Podmieniana jest tylko najniższa warstwa: ekran, timer/VBL, IKBD (bajty
pakietów), dysk. Obawa „EmuTOS przejmie Timer C, ACIA i RAMDAC" dotyczyła
gotowej binarki — w buildzie ze źródeł tego kodu po prostu nie ma.

Konsekwencje zapisane jako decyzje:

1. **Osobny obraz, nie jądro.** EmuTOS jest budowany `-mshort`
   (`int` = 16 bitów) i `-fleading-underscore`; jądro ma 32-bitowe `int`. Każdy
   wspólny nagłówek ze strukturą z `int` cicho zmienia układ. Osobny obraz to
   wyklucza. EmuTOS nie jest PIC, ale to nie problem: tablica relokacji
   (`mk_tosprg`, format GEMDOS — loader `.PRG` ATOS już ją umie) albo link pod
   stały adres w zarezerwowanym bloku TT-RAM. Punkt wyjścia: target RAM-TOS
   EmuTOS (`make prg`), który już raz wystartował pod ATOS (V10-STATUS).
2. **Vendoring całego drzewa EmuTOS** w pinowanej rewizji (nie wybranych
   plików): zmiany ATOS tylko jako nowe pliki (`bios/atos*.c`, sekcja
   `MACHINE_ATOS` w `config.h`, reguła w Makefile) + krótka seria patchy.
3. **Tablice GSX należą do AES EmuTOS** (nie do VDI i nie do jądra). Jedna
   instancja lineavars/VDI ⇒ jeden świat naraz; VBL rysujący kursor myszy może
   biec tylko wtedy, gdy świat jest bieżącym kontekstem.
4. **Persona zamrożona funkcjonalnie** (bez nowych opcodów) — ale wyścig w
   `tos_composite_now()` naprawić, bo okno i kompozycja będą wspólne.

### Czego plan wcześniej nie obejmował, a decyduje o powodzeniu

- **Wywłaszczanie świata z Timer C** — dziś gość oddaje CPU tylko w trapach.
- **Dysk: ryzyko uszkodzenia FAT** — BDOS EmuTOS i `kfat_*` na tej samej
  partycji do zapisu = dwa cache = zniszczony system plików. Na start napęd
  świata = plik-obraz (sektory przez `hdv_rw`), docelowo napęd „hostowy"
  (przechwycenie `Fopen/Fread/Fsfirst…` dla litery i obsługa przez `kfat_*`,
  jak emulacja dysku GEMDOS w Hatari).
- **Rejestry Shiftera** — programy piszą paletę (0xFF8240) i bazę ekranu
  (0xFF8201/03) wprost. Przy wyświetlaniu przez ET4000 Shifter jest wolny, więc
  kompozytor może co klatkę czytać jego rejestry i pokazywać je w oknie.
- **Rozdzielczość świata** wybierana przy starcie; zmiana rozmiaru okna ATOS to
  skalowanie w kompozytorze, nie zmiana trybu świata.
- **Fokus wejścia** — zdarzenia trafiają do świata tylko przy aktywnym oknie,
  mysz w współrzędnych powierzchni świata (z uwzględnieniem skalowania).

### Stan punktu 3 (2026-10-26)

- **Vendoring zrobiony**: `port/emutos/` = pełne drzewo EmuTOS w rewizji
  `e0f0c2333d39a487e73d8b17f62b70a95441cd32` (521 plików, 6,1 MB), skopiowane
  z **czystego klona** (`git fetch --depth 1` tej rewizji), nie z lokalnego
  drzewa build. Odtwarzalne: `tools/vendor_emutos.sh <czysty checkout>`
  (skrypt weryfikuje rewizję, odrzuca build-tree z `*.o`, aplikuje
  `port/patches/*`). `port/UPSTREAM` opisuje rewizję i listę dozwolonych zmian.
- **`MACHINE_ATOS` w `include/config.h`**: blok wyłącza Atari-hardware
  (`CONF_ATARI_HARDWARE=0`, STE/TT/Videl/MFP/DMA, ACSI/SCSI/IDE, blitter, DSP,
  MMU, SCC/MIDI/FDC, Nova/Alt-RAM) i zostawia BIOS/XBIOS/GEMDOS/VDI/AES/pulpit.
  `make 256 ELF=1 DEF='-DMACHINE_ATOS'` **przechodzi** i daje obraz
  `emutos.img` 218 382 B (referencyjny 256k: 260 282 B — różnica to wyłączony
  sprzęt).
- **`bios/atos.c` + `include/atos.h` (zrobione, etap 1 warstwy maszyny)**:
  tablica host-API (`atos_host_t`, wersjonowana, tylko `UWORD`/`UBYTE`/wskaźniki
  — zero `int`, bo ABI inne), `atos_world_init()` ustawiające `v_bas_ad`,
  `V_REZ_HZ/VT`, `v_planes`, `v_lin_wr` i `sshiftmod`, oraz
  `atos_get_current_mode_info()` wybierane w `bios/screen.c` przez
  `#elif defined(MACHINE_ATOS)` (ten sam wzorzec co Lisa/Amiga). `physbase()`
  i `logbase()` już mają gałąź „bez sprzętu" → `v_bas_ad`, więc nic więcej nie
  trzeba udawać.
- **Obraz świata buduje się**: `make 256 ELF=1 DEF='-DMACHINE_ATOS'` →
  `emutos.img` **218 484 B**; w mapie są `_atos_world_init`,
  `_atos_get_current_mode_info`, `_atos_host`.
- **Zmiany jako patch**: `port/patches/0001-machine-atos.patch` (5 plików:
  `bios/atos.c`, `bios/screen.c`, `include/atos.h`, `include/config.h`,
  `Makefile`). Zweryfikowane: czysty klon + `patch -p1` daje **dokładnie**
  drzewo `port/emutos` (diff pusty), czyli vendoring jest odtwarzalny.
- **Timer i detekcja sprzętu (zrobione)**: `atos_machine_detect()` jest wołane
  z `machine_detect()` zamiast sondowania (żadnych odczytów rejestrów), a RAM
  świata jest stałą `CONF_STRAM_SIZE` (memory.S nie chodzi po adresach).
  `atos_tick()` odwzorowuje to, co robi `bios/vectors.S` na sprzęcie, bez MFP:
  `_hz_200 += 4` na tick hosta, `frclock`/`vbclock` co tick, kolejka
  `_vblqueue` raz na klatkę, `etv_timer(20)` 50 Hz. Obraz: **218 600 B**.
- **Ekran bez sprzętu (zrobione)**: `screen_init_mode()` i
  `screen_init_address()` mają gałąź `MACHINE_ATOS` i biorą geometrię oraz
  `v_bas_ad`/`v_lin_wr` z tablicy hosta. Tablica siedzi pod **stałym adresem
  `0x03F00000`** (`ATOS_HOST_ADDR` w `include/atos.h`) — żadnego handshake'u
  ani pytania „kto woła init pierwszy": loader świata wpisuje ją tam przed
  startem. Obraz: **218 498 B**.
- **Wejście (zrobione)**: `atos_ikbd_poll()` w `atos_tick()` pobiera bajty z
  `atos_host.ikbd_read` i podaje je do **własnego parsera EmuTOS**
  (`kbd_int()` dla skanów klawiszy, `call_mousevec()` dla pakietów
  `0xF8..0xFB`), więc działają `kbdvec`/`mousevec`, powtarzanie klawiszy i
  programy, które się pod nie podpinają. Opóźnienie = jedna klatka (20 ms),
  tyle co IKBD. Obraz: **218 650 B**.
- **Co dalej w tej warstwie**: dysk (obraz-plik jako C: świata) i loader +
  wątek z własną stroną 0/VBR i wywłaszczaniem. Patch: 6 plików
  (`bios/atos.c`, `bios/machine.c`, `bios/screen.c`, `include/atos.h`,
  `include/config.h`, `Makefile`), zweryfikowany na czystym klonie.

### 2026-10-27: świat startuje (i panikuje)

Blok `CONF_* 0` w `MACHINE_ATOS` był zbyt agresywny: z wyłączonym wsparciem
Atari obraz ROM nie dochodził do `bios_init` (breadcrumbs w hookach zostawały
zerami — sprawdzone, że debugger odpowiada). Po przełączeniu na **pełne wsparcie
Atari + hooki** (nowy blok w `config.h`):

| hook | znacznik |
|---|---|
| `machine_detect` | `0x41544F31` |
| `screen_init_mode` | `0x41544F32` |
| `screen_init_address` | `0x41544F33` |
| `disk_init` | 0 (nie doszło) |
| `ticks_consumed` | rośnie |

`v_bas_ad = 0x3F8000`, `_hz_200` rośnie (3682 w 15 s), a bufor ekranu ma
**0,0583 bieli** (wcześniej 0,0000) — świat rysuje tekst konsoli na naszym
ekranie. Potem jednak **panikuje**: stos pokazuje `_dopanic`, ekran to plansza
paniki (tło z ditheringiem + komunikat), próba zapisu do ROM `0xE0012E`
z `PC=$E141CA` (wnętrze `_dopanic`).

**Panika zdekodowana z ramki `proc_stk` (0x3CC):**

```
SR=2304  PC=00E141CA            <- wewnątrz _memset (+0x58)
addr=00E0012E  opcode=48E0      <- zapis do ROM (movem)
```

Czyli: bus error wewnątrz `memset`, który pisze pod `0xE0012E` (obszar
nagłówka OS w ROM-ie). Stos w chwili paniki pokazuje `_bconin2` (konsola,
czekanie na klawisz) i ramki `_dopanic`, a `_dopanic` sam próbuje pisać pod
ten sam adres. `v_bas_ad` i baza Shiftera zgadzają się (`0x3F8000`), więc to
nie ścieżka ekranu.

**UWAGA: wcześniejsze wnioski z tego rozdziału były artefaktem instrumentacji.**

Strażnik w `util/memset.S` robił `rts` z etykiety `memset`, nie zdejmując
odłożonego `d7` — a oba wejścia (`_memset` i `_bzero_nobuiltin`) odkładają
`d7` przed skokiem. Skutek: **stos przesunięty o 4 bajty**, więc każde kolejne
wywołanie czytało argumenty o jeden long dalej. Stąd brały się „basepage
0x00E00030", „mp = rozmiar" i panika w `_ffit` — to były objawy mojego błędu,
nie EmuTOS-a.

Poprawka: `move.l (sp)+,d7` przed `rts` w `guard_bad`. Po niej pomiary
alokatora i `Pexec` trzeba powtórzyć — dopiero wtedy będą coś znaczyć.

### 2026-10-27: przyczyna paniki świata (nieintruzyjny ślad)

Po naprawie strażnika (stos!) pomiary są spójne. Ślad `memset` (zapis
ostatniego wywołania do RAM, **bez** pomijania zapisu i bez zmian stosu) i ślad
`ffit` pokazują:

```
ostatni ffit (wejście): amount=0x003EF49B  mp=&pmd  mp_mfl=0x496C  (4. wywołanie)
ostatni ffit (wyjście): MD=0x00000000  m_start=0x00000000      <- ffit zwrócił NULL
ostatni memset         : dest=0x00E00030  caller=0x00E12E16  size=0x100
```

Czyli: `alloc_tpa()` robi `md = ffit(st_ram_size, &pmd)`, dostaje **NULL**
i bez sprawdzenia woła `return md->m_start;`. Odczyt spod `m_start` w NULL
(offset 4) zwraca śmieć — akurat `0x00E00030`. Pexec bierze to jako basepage,
`init_pd_fields()` czyści 256 B pod adresem w ROM-ie → bus error → panika.

**Przyczyna `NULL` i naprawa (2026-10-27):**

`ffit()` zaokrągla żądanie w górę do alignmentu (`amount = (amount +
malloc_align) & ~malloc_align`), a `alloc_tpa()` żąda dokładnie
`ffit(-1)` = największego wolnego bloku. Jeśli długość bloku jest
**nieparzysta**, zaokrąglenie wychodzi o 2 bajty ponad blok → `ffit()`
zwraca NULL → `alloc_tpa()` dereferencjonuje NULL.

Nieparzysta długość brała się z mojego `phystop = st_base + st_size - 1`.
EmuTOS trzyma `phystop` jako **koniec rozłączny** (przy `CONF_STRAM_SIZE`
`memory.S` wpisuje stałą wprost do `_phystop`), a `getmpb()` liczy
`m_length = memtop - membot`. Poprawki:

1. `phystop = st_base + st_size` (rozłączny koniec), to samo dla `ramtop`,
2. `alloc_tpa()` sprawdza `md == NULL` i zwraca NULL zamiast dereferencji
   (defensywnie — żeby taki błąd był „brak pamięci", nie paniką).

**Wynik:** świat wchodzi na pulpit — i to widać na zrzucie Hatari
(`docs/screenshots/world-emutos-desktop.png`): pasek menu `Desk File View
Options`, dyski **A:–K:**, kosz, drukarka, kursor. Bufor ekranu: **0,4642**
bieli przy 0,4786 w referencji, różnica 9 098 px (3,55 %).

Ta różnica **nie jest błędem** — wręcz odwrotnie. Zrzut referencji
(`docs/screenshots/ref-emutos-no-disk.png`) pokazuje, że bez żadnego dysku
EmuTOS **nie rysuje nawet paska menu** (samo tło + kursor), bo nie ma z czego
wystartować pulpitu. Świat ma syntetyczny AHDI+FAT12, więc dostaje pełny
pulpit: menu `Desk File View Options`, napędy A:–K:, kosz, drukarkę.

Czyli w tej konfiguracji świat jest **bardziej funkcjonalny niż goła
referencja**. Porównanie 1:1 wymaga tej samej konfiguracji dysków po obu
stronach — do zrobienia, gdy referencja dostanie ten sam obraz dysku.

### 2026-10-27: mapa pamięci świata (dokument decyzyjny)

Powstał `docs/TOSBOX-MAPA-PAMIECI-20261027.md` — zanim ruszy linker obrazu
i skok do świata. Zbiera wymuszenia EmuTOS (sysvary pod `0x400–0x800`,
basepage pod `0x800`, `.low_stram <= 0x8000` wymuszony `ASSERT`-em),
zmierzone zajętości ATOS-a (jądro `0x20000–0x86710`, tablica `0x03F00000`,
obraz `0x03000000`) i proponuje podział: niski RAM świata
`0x800–0x7FFF`, pula ST świata `0x200000–0x3FFFFF`, obraz w TT
`0x03000000–0x03EFFFFF`, pula TT `0x03F00800–0x043FFFFF`.

Najważniejszy wniosek: **obraz świata trzeba linkować dwuczęściowo** —
`.low_stram` i sysvary w niskim RAM, reszta w TT-RAM. Dziś `emutos.ld` ma
jedno `REGION_RAM`, więc to jest pierwsza zmiana po decyzji o rozmiarach
(pytania otwarte w §6 dokumentu).

### 2026-10-27: loader świata w jądrze — pierwsza połowa działa

`system/world.c` + hook w `system/kernel_main.c` (jądro, nie BIOS!). Pomiary
z żywego ATOS-a (TF536, 64 MB TT-RAM, obraz `SYSTEM/WORLD.IMG`):

```
stage        = 3                  <- tabela + obraz gotowe
image size   = 261278 B
entry        = 0x00E00030         <- z nagłówka obrazu (offset 4)
0x03000000   = 60 2e 02 06 00 e0 00 30   <- obraz NAPRAWDĘ leży w TT-RAM
0x03F00000   = version 2, tt_size 0x3FC9E  <- tablica hosta wypełniona
```

Czyli ATOS potrafi: wypełnić tablicę hosta pod stałym adresem i wczytać obraz
świata do TT-RAM przez własny czytnik FAT (`kfat_load_path`).

**Co jeszcze nie jest zrobione — i wymaga decyzji, nie kodu:**
- obraz jest zbudowany jako **ROM** (entry `0xE00030`). Do wątku potrzebny jest
  obraz, którego kod i dane leżą w TT-RAM, a sysvary i strona 0 w niskim RAM
  (świat ma własną stronę 0). To jest otwarta **mapa pamięci świata**
  (recenzja §3.4) — najpierw projekt, potem linker,
- skok: strona 0 + VBR + przełączanie kontekstu,
- wywłaszczanie z Timer C (`pending_ticks` już po stronie świata),
- prezentacja bufora w oknie WM.

### Recenzja 2026-10-27: poprawki i nowe stanowisko

Recenzja (`TOSBOX-WNIOSKI-20261027.md`, porównanie zrzutów piksel po pikselu)
wykazała, że „dowód obrazkowy" i „Timer C nie dochodzi" były błędami mojego
testu, nie sprzętu. Wdrożone:

- **ABI tablicy hosta v2**: wyłącznie `ULONG`/`LONG`/wskaźniki. Świat jest
  `-mshort`, więc `UWORD`-owy argument leci na stos jako 2 bajty, a jądro
  czyta 4 — `read_sectors` brałby `count`/`buffer` z przesuniętych miejsc.
- **Ticki**: `atos_tick_isr()` tylko liczy `pending_ticks`; `atos_ticks_consume()`
  robi VBL/etv/IKBD w kontekście świata, z limitem 50 i semaforem `vblsem`
  (dekrement/przywrocenie jak w `bios/vectors.S`).
- **Mapa pamięci**: `st_base/st_size`, `tt_base/tt_size`. `phystop` =
  **ostatni** bajt bloku ST (wcześniej „pierwszy za", więc ROM start brał
  `0x400000` jako initial SSP i czytał poza RAM → bus error).
- **Nowe stanowisko**: obraz **256k ROM**, zwykły ST mono, bez TF536 i VOFA;
  ekran = bufor w ST-RAM (`0x3F8000`), Shifter wskazuje na niego, więc zrzut
  pokazuje dokładnie świat. Timer C z `IERB|=0x20` **i** `IMRB|=0x20`
  (brak IERB tłumaczy `IPRB/ISRB=0`), preskaler /200, `TCDR=246`, nibble
  Timera D nietknięte. Tablica samo-hosta w `.bss` (RAM, nie `const` w ROM).
- **Narzędzia**: `atos2-tools/scenario_world_rom.py` (zrzut + `savebin` +
  liczniki z tablicy), `fb2png.py` (1bpp→PNG), `cmp_fb.py` (porównanie
  liczbowe: piksele różne, udział bieli).

**Baseline (referencja, niezmodyfikowany EmuTOS 256k, ta sama konfiguracja):**
pulpit wchodzi — `docs/screenshots/ref-emutos-desktop-st-mono.png`,
udział bieli **0,4786**, 0 różnic wobec siebie.

**Świat w tej samej konfiguracji:** udział bieli **0,0000**, 122 526 px różnicy
(47,86 %) — czyli nic nie narysował. W logu: `Bus Error writing at address
$e0012e, PC=$e0bf8a` = `_memset+0x58` — coś czyści pamięć pod adresem w ROM-ie.
To następny konkretny błąd do znalezienia; konfiguracja jest dobra, bo
referencja w niej wchodzi.

### Pierwsze uruchomienie świata (2026-10-26)

Zbudowany świat (`-DTARGET_PRG -DMACHINE_ATOS -DATOS_SELFTEST
-DATOS_HOST_OBJ=atos_selfhost_table`, 218 716 B) wgrany jako
`\SYSTEM\EMUTOS.IMG` z `BIOS.CFG auto_tos=1, boot-device 2, boot-id 128`
(loader skanuje katalog SYSTEM na urządzeniu startowym — nie BIOS).

Pierwszy przebieg: świat padał na `Bus Error writing at address $0, PC=$2dc4`.

**Przyczyna (znaleziona i naprawiona):** to nie brak strony 0, tylko
`vecs_init()` w `bios/bios.c`. Przy `!CONF_ATARI_HARDWARE` EmuTOS kopiuje
8 bajtów nagłówka OS na adres 0, żeby **udawać sprzęt Atari** („pierwsze dwa
longi są routowane do ROM-u"). Świat chodzi jednak na prawdziwym Atari, gdzie
0..7 to właśnie ROM — więc zapis kończy się bus errorem. Gałąź dostała
`&& !defined(MACHINE_ATOS)`.

Po poprawce świat przechodzi inicjalizację: brak bus errorów, maszyna żyje
(min. 60 s), ekran jest zapełniony wzorem — to stan po inicjalizacji, a nie
awaria. Kolejne dwie rzeczy do zmierzenia: (a) czy to ekran „czekam na
urządzenie startowe" (brak dysku w warstwie maszyny), (b) geometria: świat
rysuje 800×600 mono (bo w tej konfiguracji karta VOFA chodzi w 800×600,
stride 100), a nie 640×400 — w docelowym modelu to nie ma znaczenia, bo
kompozytor czyta bufor świata, ale w teście `-DATOS_SELFTEST` musi się
zgadzać z trybem karty.

Wniosek dla modelu bez zmian: strona 0 i VBR muszą należeć do świata, żeby
EmuTOS mógł robić swoje sztuczki ze stroną zerową — ale pierwszy realny błąd
był inny i już go nie ma.

**Dowód, że świat naprawdę działa (odczyt sysvarów po starcie):**

| adres | co | wartość | skąd |
|---|---|---|---|
| 0x42E | `_memtop` | `0x00400000` | `atos_machine_detect` → `phystop = host->ram_bytes` |
| 0x44E | `_v_bas_ad` | `0x00C00000` | `atos_screen_init_address` → `host->screen` |
| 0x5A0 | cookie jar | `_CPU = 0x1E` (68030), `_VDO = -1` | inicjalizacja EmuTOS |
| 0x800 | sektor startowy | same zera | **brak dysku** w warstwie maszyny |

Czyli EmuTOS przeszedł inicjalizację na naszym „sprzęcie" i zatrzymuje się
dokładnie tam, gdzie kończy się warstwa maszyny: nie ma z czego wystartować.

**Dysk — podłączony (2026-10-26):** `atos_host_t` ma `read_sectors`/
`write_sectors` (512 B, `count` sektorów) + `disk_sectors`, a `bios/atos.c`
`atos_rw()`, `atos_disk_init()` i `atos_disk_info()`. W `bios/disk.c` świat
pożycza numerację ACSI: `majors[]` dostaje `0`, `bus_init()` woła
`atos_disk_init()` (jednostka 2 = ACSI 0), `disk_rw`/`disk_get_capacity`/
`disk_mediach` mają gałąź `MACHINE_ATOS`, a `disk_init_one()` dla świata
pomija `internal_inquire` i sondowanie pojemności — bierze `atos_disk_info()`
i od razu robi `atari_partition()`, więc cały skan AHDI i BPB zostaje EmuTOS-a.
Build: `emutos.img` **220 808 B**.

Dysk dla selftestu: `bios/atos_selfdisk.c` **syntetyzuje** obraz w locie
(sektor 0 = root AHDI z partycją BGM od sektora 2, dalej 720 KB FAT12: BPB,
2×FAT, pusty katalog główny — bez AUTO). Zero binarnych blobów w repo, a cały
skan partycji i FAT zostaje kodem EmuTOS. `emutos.img` **221 408 B**.

**Stan po tym kroku:** świat startuje, ustawia `_memtop`/`_v_bas_ad`, montuje
dysk (GEMDOS nie zgłasza błędu) i **zatrzymuje się w pętli oczekiwania na
`_hz_200`** — procesor stoi na `cmp.l 0x4BA,d2 / bgt`, `_hz_200 = 0`. To jest
dokładnie brak zegara: w selftest nikt nie woła `atos_tick()`, bo normalnie
robi to ATOS z Timer C. Ekran jest pusty, bo świat czeka, zamiast rysować.

Wniosek: warstwa maszyny jest kompletna poza **źródłem ticka**.

Próba z MFP Timer C (`bios/atos_selftick.S`, start z `atos_screen_init_mode`,
bo `mfp_init()` w `bios_init()` wyłącza przerwania MFP-a): rejestry wychodzą
poprawnie — VR=0x40, IMRB=0x20 (timer C), TCDCR=0x70 (preskaler /200),
TCDR=61 (~201 Hz), IPRB/ISRB=0, wektor 0x114 → nasz ISR, VBR=0, SR=0x2000 —
ale `_hz_200` stoi na 0, a świat siedzi w `stop #0x2000` (normalne idle
EmuTOS). Czyli w tej konfiguracji (TF536 + VOFA) przerwanie Timer C nie
dochodzi do CPU.

To ograniczenie **stanowiska testowego**, nie modelu: w systemie docelowym
ATOS ma własny Timer C i wola `tick()` z tablicy hosta.

**Obejście w selftescie (działa):** VBL z układu wideo (autowektor poziomu 4,
wektor 28 = 0x70) zamiast MFP-a. Po podmianie wektora: `_hz_200` = 4056,
`frclock` = 1065, a świat idzie **znacznie dalej** — PC w `_GSX_ENTRY`
(czyli AES/VDI już pracuje). Do tego znacznik malowany z
`atos_screen_init_address()` (jasny pas w 1/3 wysokości) dowodzi, że świat
rysuje na powierzchni, którą dostał — zrzuty:
`docs/screenshots/world-screen-marker.png` (świat) i
`world-control-atos-only.png` (ten sam obraz bez `auto_tos`, identyczny →
tło to pozostałość ATOS-a, nie świat).

**Następny krok:** świat staje w `_GSX_ENTRY` i nie maluje pulpitu — to ta
sama klasa problemu co `v_opnwk` w porcie jądra. Do sprawdzenia: czy GSX
czeka na wejście/wyjście VDI, czy na `v_opnwk` z parametrami z hosta.

### Kolejność (recenzja §6)

1. `atos_math.c` + test hostowy — **zrobione** (`tests/test_atos_math.c`,
   `make check-tosbox-math`, 200 000 losowych par; pierwsza wersja dzieliła
   100/7 = 7 i mnożyła 640·400 = 59392).
2. Decyzja o modelu i osobnym obrazie — **zapisana tutaj**; ścieżka „VDI w
   jądrze" usunięta z buildu (żadnych symboli `tosbox` w KERNEL.SYS).
3. Vendoring EmuTOS + `MACHINE_ATOS` (config.h + `bios/atos.c`: ekran, timer,
   VBL; reszta sprzętu wyłączona), build obrazu RAM-TOS.
4. Wątek świata na mechanizmie async: strona 0/VBR + **wywłaszczanie z Timer C**.
5. Kryterium etapu: **pulpit EmuTOS w oknie ATOS**, mysz i klawiatura (pakiety
   IKBD). Programy TOS uruchamia się dopiero z tego pulpitu.
6. Dysk: obraz-plik jako C: świata, potem napęd hostowy.
7. SysInfo/Kobold/Papyrus z pulpitu EmuTOS w oknie, bez zmian w AES/VDI/BDOS.
8. Kolor (ST-Low/Mid) i odczyt rejestrów Shiftera w kompozytorze.

## (historyczne) Dlaczego port, a nie gość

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

## (NIEAKTUALNE — patrz §0) Gdzie mieszka port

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

## (NIEAKTUALNE — ścieżka usunięta) Stan integracji z jądrem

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
