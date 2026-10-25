# Warstwa zgodności TOS w ATOS 2.1 — analiza architektury

Data: 2026-10-25. Zakres: cała warstwa (model wykonania, pamięć, przerwania,
pokrycie API, semantyka błędów, diagnostyka, proces testowania), nie konkretne
programy. Źródła: `system/tos_prg.c` (4031 l.), `tos_vdi.c`, `tos_gdos.c`,
`tos_entry.S`, `tos_module.S`, `kernel_module.c`, dokumenty w `docs/`,
`compat/README.md`, `tests/`, `work/emutos-build`.
Wcześniejszy dokument `ANALIZA-TOS-20261025.md` (Kobold/Papyrus) jest
szczegółowym przykładem problemów opisanych tu ogólnie.

## 1. Wniosek

Warstwa TOS nie jest „prawie gotowa z kilkoma brakami”. To ręcznie pisana
persona (~6 000 linii) rozwijana **od programu do programu** (SysInfo → LDW →
AtariSoft): każdy nowy program dokłada kilka poprawek i odsłania następny
brak. Punkt odniesienia: EmuTOS ma ~43 000 linii samego GEMDOS+VDI+AES
(`work/emutos-build`: AES 16 k, VDI 18 k, BDOS 8,6 k).

Trzy przyczyny strukturalne, ważniejsze niż pojedyncze brakujące funkcje:

1. **Brak specyfikacji i testów zgodności.** `tests/{bios,gemdos,aes,prg,memory}`
   zawierają tylko README („binaria czekają na decyzję V10-C”). Jedynym
   kryterium jest „czy dany program ruszył”. Nie ma tabeli kontraktów
   (wejście/wyjście/błędy) dla wywołań.
2. **Ciche zera.** Nieobsłużone AES, VDI i BIOS zwracają 0 i nie wypełniają
   tablic wyjściowych. Program dostaje „sukces” z zerami w środku i pada
   daleko od przyczyny (Kobold: brak `vst_point` → dzielenie przez 0 wiele
   instrukcji dalej). Tylko GEMDOS poprawnie zwraca `EINVFN (-32)`.
3. **Model wykonania jest „jeden program, w trybie nadzorcy, na dzielonej
   stronie wektorów”.** To wystarczało dla SysInfo, ale blokuje Pexec,
   akcesoria, przerwania VBL/etv_timer i wielozadaniowość z planu systemu.

Decyzja strategiczna (warianty A/B/C z `docs/EMUTOS-INTEGRATION.md`) formalnie
zapadła na „wariant B” (`docs/V10-STATUS.md`), ale utknęła na toolchainie
i kod rozwijał się dalej jako wariant A („LEGACY”). W `work/emutos-build` są
dziś zbudowane obrazy EmuTOS (`etos256us.img` 22.09, `etos512us.img` 09.10,
`emutos-256k-elf.img`), więc tamten bloker najpewniej już nie istnieje (do
potwierdzenia). **Tę decyzję trzeba zamknąć, zanim powstanie kolejna porcja
poprawek** — sekcja 5.

## 2. Jak warstwa działa dziś (fakty z kodu)

| Element | Stan |
|---|---|
| Moduł `TOS.SYS` | 264 B. Rezerwuje tylko bufor ekranu 64 KB. GEMDOS/BIOS/XBIOS/AES/VDI są wkompilowane w `KERNEL.SYS` (`TOS_OBJS`). „Moduł” nie jest modułem zgodności. |
| Loader | Własny (`kernel_tos_run_program`). Relokacja poprawna. TPA: bump allocator 0x04000000–0x05000000 (górne 16 MB TT-RAM), program dostaje całość do szczytu. Ignoruje `ph_prgflags`. |
| Tryb CPU | Gość działa **w trybie nadzorcy, IPL 5**, z SSP = USP w swojej TPA (`asf_tos_enter`). |
| Wektory | Wspólna strona 0x000–0x800 z jądrem, VBR = 0. Na czas programu jądro podmienia 13 wektorów (2–8, 10, 11, trapy 1/2/13/14) i przywraca po wyjściu. |
| Tryb synchroniczny | `kernel_tos_run_program()` blokuje wywołującego (syscall 65) aż do Pterm. |
| Tryb async | Kooperacyjny: gość oddaje CPU tylko w wywołaniach OS (`tos_async_yield`, co ≥246 tików), przy każdym przełączeniu kopiowane jest **całe 2 KB** strony 0x8–0x800 i podmieniany VBR/CACR. Brak wywłaszczania. |
| Instancje | **Jedna** naraz (`tos_active`, `tos_async_state` – globalne). Cały stan persony to zmienne globalne. |
| Ekran | Prywatny bufor (mono 640×400 lub planarny), kompozytor konwertuje go do okna. VDI rysuje tylko mono. |
| Czas | Utrzymywany jest wyłącznie `_hz_200` (0x4BA). `_frclock`/`_vbclock` (0x466/0x462), kolejka VBL (0x456/0x4CE) i `etv_timer` (0x400) – nie. |

## 3. Problemy strukturalne

### 3.1 Model wykonania
- **Tryb nadzorcy z IPL 5**: VBL (poziom 4) jest zawsze zamaskowany u gościa,
  a program ma pełny dostęp do sprzętu i strony wektorów jądra. Programy, które
  czekają na `_frclock`, instalują `etv_timer` (przez `Setexc` – wpis się
  zapisze, ale nikt go nie wywoła) albo dokładają się do kolejki VBL, **wiszą
  albo nie mają czasu**. To kandydat na „Papyrus stoi bez żadnych wywołań”.
- **Brak wywłaszczania gościa**: program w pętli bez wywołań OS zamraża
  cały system (async oddaje CPU tylko w trapach). Kłóci się z planem
  `PROJEKT-MODEL-SYSTEMU.md` („wywłaszczanie jest w kernelu, brakuje tylko AES”) –
  dla gościa TOS wywłaszczania nie ma.
- **Przekazywanie wyjątków do handlerów programu jest błędne**
  (`tos_fault_stub`: SP zostaje 16 B poniżej ramki; `asf_tos_fault11`: skok pod
  stare A0). Szczegóły i poprawka w `ANALIZA-TOS-20261025.md` §6. Uśpione przy
  VBR=0, aktywne w trybie async.

### 3.2 Procesy i pamięć
- **Pexec**: tylko tryb 0; brak 3/4/5/6/7 (launchery, shelle, overlaye,
  programy ładujące moduły). Zagnieżdżenie zapisuje część globalnego stanu
  (`tos_state_save`) i ponownie przechodzi cały start (wektory, okno, kolejki),
  więc dziecko nadpisuje środowisko rodzica.
- **Mshrink nie oddaje TPA**: zmniejsza tylko `tos_process_limit`, a
  `tos_tpa_next` stoi na szczycie. Rodzic zawsze ma całe 16 MB, więc
  **Pexec dziecka nie dostaje pamięci** (kod -6).
- **Linia poleceń w Pexec** jest w formacie Pascala (bajt długości + tekst), a
  przekazywana jest jako zwykły C-string – bajt długości trafia do argumentów.
- **`ph_prgflags` ignorowane**: programy bez flagi TT-RAM (stare gry, dema,
  wszystko, co używa 24-bitowych wskaźników lub DMA) i tak lądują w TT-RAM.
  Brak puli ST-RAM dla TPA.
- **Kody wyjścia**: `Pterm` czyta kod tylko wtedy, gdy `tos_ptr_plausible(usp)`,
  a ta funkcja akceptuje wyłącznie adresy < 0xC00000. TPA leży od 0x04000000,
  więc **każdy program kończy się kodem 0**, niezależnie od `Pterm(n)`.
  Ta sama funkcja wyłącza zrzut stosu i opcode przy faultach.

### 3.3 Semantyka błędów
| Warstwa | Nieobsłużone wywołanie | Powinno |
|---|---|---|
| GEMDOS | -32 EINVFN ✅ | – |
| BIOS | **0** (np. `Rwabs` = „sukces”, `Getmpb` nic nie wypełnia) | -32 / wypełnione struktury |
| XBIOS | do sprawdzenia per opcode | funkcja nieznana → zwrot opcode (zachowanie TOS) |
| AES | **0**, `intout[0]=0` | 0 to w AES „błąd” – OK dla części, ale np. `appl_find` musi dać -1, `wind_calc` musi wypełnić intout |
| VDI | **nic** – `ptsout`/`intout` nietknięte, `contrl[2]/[4]` nieustawione | zawsze wypełnione wyjście o zadeklarowanej długości |

Bez reguły „żadnych cichych zer” każdy brak będzie znowu wyglądał jak
tajemniczy fault w programie.

### 3.4 Pokrycie API (stan z kodu)

| Warstwa | Zaimplementowane | Najważniejsze braki |
|---|---|---|
| GEMDOS | 40 funkcji | Fdup/Fforce (0x45/0x46), Fdatime (0x57), Cconrs (0x0A), Ptermres (0x31), Tsettime, AUX/PRN (0x03–0x05, 0x10–0x12), Pexec 3–7, całe rozszerzenia MiNT |
| BIOS | 8 z 12 | Getmpb (0), Rwabs (4), Tickcal (6), Mediach (9) |
| XBIOS | ~20 | Keytbl, Random, Cursconf, Settime/Gettime, Bioskeys, Ikbdws, Jdisint/Jenabint, Kbrate, Blitmode, funkcje TT/Falcon (EsetShift, VsetMode, mon_type) |
| AES | ~45 opcodów (część to no-opy) | rsrc_load/free/saddr, wind_calc/find/new, form_do/keybd/error, graf_* 70–76, fsel_*, appl_find/read/write/getinfo, shel_write/get/envrn, scrp_*; menu_* to no-opy (brak paska menu) |
| VDI | ~45 opcodów, tylko mono, jeden font | vst_point, v_pmarker, vr_recfl, v_contourfill, v_escape, vex_*, kolor (2/4/8 płaszczyzn), `work_out` w ptsout |
| Line-A | 8 z 16 | sprite (A00A–A00C), copy raster (A007), text blit (A008) |
| Środowisko | `_hz_200`, cookie jar, część sysvars | `_frclock`, `_vbclock`, `_vblqueue`, `etv_timer`, `_shell_p`, `hdv_*`, `_bootdev` |

### 3.5 AES jako model
Dzisiejszy AES zakłada **jedną aplikację**: `ap_id = 1`, `ap_count = 1`,
brak potoku komunikatów między aplikacjami, brak akcesoriów, menu bez
rysowania, `form_dial` jako no-op. Plan systemu (XaAES-podobny, wiele
aplikacji GEM w oknach ATOS) wymaga AES wieloaplikacyjnego – to inny projekt
niż łatanie obecnego dispatchera.

### 3.6 Diagnostyka i proces
- Liczniki (`kdbg_*`, `tos_call_log`, `tos_aes_opcount`,
  `tos_note_unsupported`) istnieją, ale raporty testów opierają się na
  pojedynczych licznikach i Hatari; listy nieobsłużonych wywołań nie ma
  w żadnym raporcie. Dlatego Papyrus przez kilka sesji był „tajemnicą”.
- Dokumentacja jest częściowo sprzeczna z kodem (`PRZEGLAD-PRACY.md` §2.3
  sam to stwierdza) – trudno wiedzieć, co jest prawdą.
- `tos_prg.c` to 4 000 linii mieszające loader, GEMDOS, BIOS, XBIOS, AES,
  okno, kompozytor i async. Zmiana w jednym miejscu łatwo psuje inne.

## 4. Co z tego wynika

Dalsze dopisywanie funkcji w obecnym modelu da kolejne pojedyncze sukcesy
(Kobold pewnie ruszy po `vst_point`), ale nie da warstwy zgodności: każdy
większy program (Papyrus, PixArt, Papillon) dotknie Pexec, rsrc_load, VBL,
koloru, form_do – i to jest kilka miesięcy pisania od nowa tego, co jest
w EmuTOS, bez testów, które powiedzą, kiedy jest „dobrze”.

## 5. Opcje (do decyzji)

### A. Dalej własna persona – ale według specyfikacji
- Kontrakt każdej funkcji z EmuTOS/TOS 2.06 + test `.PRG` uruchamiany na
  EmuTOS i ATOS (porównanie wyników – dokładnie to, co planuje
  `tests/README.md`).
- Najpierw model wykonania (3.1, 3.2), potem pokrycie API.
- **Plus**: pełna kontrola, okna per aplikacja zgodne z wizją systemu.
- **Minus**: największy nakład (AES + VDI z kolorem to dziesiątki tysięcy linii),
  zgodność rośnie powoli.

### B. Komponenty EmuTOS (BDOS/VDI/AES) w module TOS.SYS nad jądrem ATOS
- Prawdziwy moduł GPL (to, co miał robić `TOS.SYS`); jądro daje BIOS/XBIOS,
  pamięć, przerwania, dysk, powierzchnię ekranu.
- **Plus**: zgodność GEMDOS/VDI/AES od razu na poziomie EmuTOS.
- **Minus**: AES EmuTOS zakłada, że jest jedynym GEM-em i posiada cały ekran
  – okna per aplikacja w ATOS nadal wymagają osobnej pracy; trzeba dostarczyć
  sysvars, VBL, Line-A, cookie zgodnie z oczekiwaniami EmuTOS.

### C. „TOS-box”: EmuTOS RAM-TOS jako gość w oknie
- Już udowodnione: `emu256pl.prg` startuje pod loaderem ATOS (milestone w
  `V10-STATUS.md`). Mechanizm async już robi to, czego potrzebuje maszyna
  wirtualna: osobną stronę 0x0–0x800, osobny VBR, osobny stos, przełączanie.
- ATOS dostarcza „sprzęt”: ekran (prywatny bufor → okno, mono i kolor),
  wstrzykiwanie zdarzeń IKBD, tyknięcia Timer C/VBL, dysk (hdv_rw → FAT ATOS lub
  obraz), wyjście.
- **Plus**: najwyższa zgodność najmniejszym kosztem; własnego kodu zostaje
  tylko interfejs host↔gość. Przy okazji daje **platformę referencyjną** do
  testów zgodności dla A.
- **Minus**: wewnątrz okna jest jeden świat TOS (pulpit EmuTOS, jedna
  aplikacja naraz + akcesoria) – nie „każda aplikacja jako okno ATOS”.
  Wymaga wywłaszczania gościa (Timer C → przełączenie kontekstu), bo EmuTOS
  w pętli zdarzeń nie oddaje CPU sam.

### Rekomendacja
**C teraz, A docelowo i tylko tam, gdzie daje wartość.**
1. TOS-box daje użytkownikowi realną zgodność (Papyrus, PixArt, Kobold
   w oknie) i jest od razu referencją do testów.
2. Obecna persona zostaje jako szybka ścieżka dla prostych programów
   i jako zalążek wariantu A (aplikacje GEM jako natywne okna), ale rozwijana
   już tylko według kontraktów i testów porównawczych z TOS-boxem.

B ma sens, jeśli celem jest jeden GEM na całym ekranie ATOS (zamiast
pulpitu ATOS) – przy obecnej wizji (pulpit ATOS + okna) daje mniej niż C.

## 6. Plan

### Etap 0 – poprawki niezależne od wyboru (małe, każda z testem)
1. Reguła „żadnych cichych zer”: nieobsłużone BIOS → -32; VDI zawsze
   wypełnia zadeklarowane wyjście i `contrl[2]/[4]`; AES → zdefiniowana odpowiedź
   per opcode; każde nieobsłużone wywołanie w raporcie z przebiegu.
2. `tos_ptr_plausible()` i `kernel_linef_op` z zakresem TPA (naprawia też kody
   wyjścia `Pterm`).
3. Poprawka stubów przekazujących wyjątki (`tos_entry.S`).
4. `_frclock`/`_vbclock` + wywoływanie `etv_timer` i kolejki VBL z Timer C
   (lub z VBL, jeśli będzie odmaskowane).
5. `ph_prgflags`: ST-RAM dla programów bez flagi TT-RAM.
6. Mshrink oddaje TPA; Pexec 3/4/5/6; poprawna linia poleceń (Pascal).

### Etap 1 – decyzja i fundament
- Zamknięcie decyzji A/B/C (zapis w `docs/`, unieważnienie sprzecznych
  dokumentów).
- Napisanie pierwszych `.PRG` z `tests/` (gemdos, bios, xbios, prg, memory)
  i uruchomienie ich na EmuTOS (obraz z `work/emutos-build`) – wyniki EmuTOS
  stają się wzorcem.

### Etap 2 (dla C) – TOS-box
- Gość = EmuTOS RAM-TOS w kontekście async (strona 0, VBR, stos już są).
- Wywłaszczanie gościa z Timer C (dziś tylko yield w trapach).
- Interfejs host↔gość: ekran (mono → kolor), IKBD/mysz, czas, dysk, wyjście.
- Kryterium: SysInfo, Kobold, Papyrus uruchamiają się w oknie bez zmian w EmuTOS.

### Etap 2 (dla A) – persona według kontraktów
- Rozbicie `tos_prg.c`: loader / GEMDOS / BIOS+XBIOS / AES / okno+kompozytor /
  async – osobne pliki z osobnymi testami hostowymi.
- Kolejność: model wykonania (3.1–3.2) → AES zasobów i okien (rsrc_*, wind_calc,
  form_do) → VDI kolor i fonty → AES wieloaplikacyjny.
- Kryterium każdego kroku: test `.PRG` daje ten sam wynik na EmuTOS i ATOS.

## 7. Jak mierzyć postęp
Zamiast „program X ruszył/nie ruszył”:
- liczba testów zgodności zgodnych z EmuTOS (per warstwa),
- lista nieobsłużonych wywołań z każdego przebiegu programu (z `tos_note_unsupported`),
- macierz programów (SysInfo, Kobold, Papyrus, PixArt, Papillon, Stardust)
  × pierwsze nieobsłużone wywołanie / pierwszy fault – aktualizowana
  automatycznie przez harness.

## 8. Werdykt po audycie kodu (2026-10-25): Etap 0 teraz, TOS-box jako port — nie „proof"

Audyt (stan kodu z 2026-10-25) potwierdza rekomendację C, ale **obala jej
najtańszą wersję**. Fakty:

- EmuTOS 1.4 jest w repo **ze źródłami** i buduje się naszym `m68k-elf-`
  (`make 256 ELF=1`, obrazy w `work/emutos-build`).
- RAM-TOS EmuTOS **już działa pod ATOS — jako przejęcie całej maszyny**
  (loader `loader/tos.c`, `auto_tos=1`, dowód: `docs/screenshots/v10-prg-3.png`).
  To nie okno: `tos_load_once` robi `jmp` do gościa i **nigdy nie wraca**.
- „EmuTOS jako gość async z prywatnym ekranem" wymaga rzeczy, których nie ma:
  - **wywłaszczania** (dziś yield tylko w trapach; ISR świadomie odmawia
    przełączenia przy SR > 0x500),
  - **oddania sprzętu**: gość chodzi w trybie nadzorcy bez izolacji (brak MMU w
    jądrze), więc EmuTOS przejmie wektor Timer C (0x114), ACIA/IKBD i RAMDAC —
    ATOS traci własny tick i wejście,
  - **dysku sektorowego** (RWABS/`hdv_rw`) — ATOS ma tylko `kfat_*` po ścieżkach,
  - **przepustu trapów** (persona posiada trapy #1/#2/#13/#14),
  - palety per okno i zmiennego stride ekranu gościa,
  - **relinku RAM-TOS powyżej ATOS**: dziś baza `0x2140` koliduje z `g_system`
    pod `0x21E0`.
- Szacunek: ~600–1200 linii warstwy portu (bios/screen, MFP, IKBD, dysk,
  Bconout) + ~350–550 linii „box" (start, wywłaszczanie, prezentacja).

Wniosek: **C-w-oknie ≈ B + wywłaszczanie + kompozycja**, czyli ten sam port
EmuTOS→ATOS, tylko z dodatkowym kosztem. C-w-pełnym-ekranie już mamy i to jest
ścieżka dla gier/dem (bijących w sprzęt), których persona w oknie nie obsłuży
nigdy.

### Rekomendacja na następną sesję

1. **Dokończyć Etap 0** (małe, testowalne, potrzebne w obu wariantach):
   a. 0.6 `Mshrink` (oddaje TPA, poprawia `p_hitpa`) + `Pexec` 3/4/5/6 +
      linia poleceń w formacie Pascala — bez tego nie ma launcherów i overlayów.
   b. 0.1 reszta „żadnych cichych zer": XBIOS default → −32, AES wypełnia
      `intout[1..]`, Line-A; **plus drukowalna lista nieobsłużonych wywołań**
      (`kdbg_unsup_rec` nie ma konsumenta) — bez tego każdy kolejny krok to
      znowu zgadywanie.
   c. 0.5 ST-RAM TPA dla programów bez `PF_TTRAMLOAD` (realnie ≤ ~3,35 MB;
      tytuły 2 MB wymagają jeszcze `Mxalloc`/danych w TT).
2. **rsrc_load (110) + `rsrc_gaddr` z prawdziwym `ap_ptree` (112)** — ~300
   linii portowanych z EmuTOS `aes/gemrslib.c`; to twarda brama dla Papyrusa,
   PixArta i Papillona. Robić **tylko** jeśli GEM-aplikacje w oknach są celem na
   najbliższe tygodnie; TOS-box i tak by je zastąpił.
3. **TOS-box dopiero jako Etap 2**, z jawną decyzją o modelu izolacji
   (wywłaszczanie + oddanie sprzętu) i spike'em: relink EmuTOS powyżej ATOS i
   pierwsze 3 hooki (ekran, timer, klawiatura). Kryterium: pulpit EmuTOS rysuje
   się w buforze ATOS bez dotykania RAMDAC.

Czego **nie** robić: dalej łatać personę opcode po opcode bez testów
(`tests/{aes,bios,gemdos,xbios,vdi,prg,memory}` to nadal same README).
