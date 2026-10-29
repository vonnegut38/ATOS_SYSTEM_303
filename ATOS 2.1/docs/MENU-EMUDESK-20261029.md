# Pasek menu w stylu EmuDesk (2026-10-29)

Górny pasek pulpitu ma teraz cztery menu jak EmuDesk: **DESK · FILE · VIEW · OPTIONS**.

| menu | pozycje |
|---|---|
| DESK | ABOUT ATOS…, SYSTEM INFO, TASK MANAGER |
| FILE | OPEN, SHOW INFO…, NEW FOLDER…, RENAME…, COPY, CUT, PASTE, DELETE…, FORMAT FLOPPY…, RUN…, CLOSE WINDOW |
| VIEW | MY ATARI, TRASH, SORT BY NAME / DATE / TYPE, REFRESH |
| OPTIONS | SETTINGS…, THEMES…, OPEN TERMINAL, SAVE DESKTOP |

Obsługa: klik w tytuł albo **F10**, strzałki ←/→ przełączają menu, ↑/↓ pozycję,
Enter wybiera, Esc zamyka.  Operacje na pliku działają na pozycji zaznaczonej
(jednym kliknięciem) w oknie plików; NEW FOLDER i PASTE — w folderze tego okna.

## Jak to jest zbudowane

* **`\SYSTEM\MENU.CFG`** opisuje menu (`[TYTUŁ]`, `ETYKIETA=akcja`, `-` = kreska).
  Akcja `*X` to wbudowana funkcja pulpitu (T terminal, R run, S zapis pulpitu,
  M My Atari, B kosz, O otwórz, W zamknij okno, F odśwież, 0/1/2 sortowanie),
  inna akcja to program z argumentami; `%s` = zaznaczony plik, `%d` = folder okna.
  Brak pliku = dawne menu FILE/OPTIONS.  Menu można zmieniać bez kompilacji.
* **FILEOPS.APP** (system/fileops.c) — okna dialogowe operacji: ABOUT, INFO,
  NEWDIR, RENAME, COPY/CUT/PASTE (schowek `\SYSTEM\CLIP.TXT`, kopiowanie folderów
  rekurencyjnie), DELETE (do kosza), FORMAT, SELFTEST.  Po zmianie prosi pulpit
  (usługa `SYSTEM.DESK`, wiadomość `FREF`) o odświeżenie okna plików.
  Dawne okienko INFO z menu kontekstowego też przeszło do FILEOPS.
* **Formatowanie dyskietki** — jądro, `system/kernel_floppy.c`, wywołanie
  `ATOS_CALL_FLOPPY_FORMAT` (91), krok po kroku (ścieżka po ścieżce), więc pulpit
  żyje w trakcie: op 0 = format ścieżki (WD1772 *write track*, obraz ścieżki jak
  w EmuTOS `flopfmt`), op 1 = boot sektor z BPB Atari 720 KB + 2×FAT + katalog
  główny (+ etykieta), op 2 = odczyt kontrolny boot sektora tym samym DMA, głowica
  na 0 i ponowny *mount* czytnika BIOS-u.  Hatari nie umie *write track* dla
  obrazów .ST/.MSA — wtedy wykonuje się szybki format (op 1) i komunikat to mówi.

## Pułapki znalezione po drodze

1. **DESKTOP.APP i okno 32 KB.** Pulpit jest PIC (`-mpcrel`) i tekst+dane+BSS
   muszą zmieścić się w ±32 KB.  Tablice BSS (kosz, ikony, kolejka wiadomości,
   raport systemu, menu) przeszły na stertę, **jednym** przydziałem — proces ma
   tylko 8 bloków sterty (`USER_MEMORY_BLOCKS`).
2. **Dzielenie w aplikacji = skok pod adres bezwzględny.** libgcc nie jest PIC:
   `x/3` wołało `__udivsi3` przez `jsr` absolutny i aplikacja (nierelokowana)
   lądowała w BSS (illegal instruction).  Aplikacje z dzieleniem linkują
   `app_math.o` (jak SETTINGS).
3. **DMA przy zapisie na dyskietkę.** Odpytywanie statusu FDC słowem 0x0080
   przełączało bit zapisu DMA (0x100) → reset DMA → licznik sektorów 0 → FDC
   zapisywał zera.  W czasie zapisu sterownik odpytuje słowem 0x0180.
4. Pozycja `draw` ma tekst 32-bajtowy: dłuższe linie dialogu są dzielone.

## Test (Hatari, Mega ST + TF536 + ET4000)

* menu: F10, →, ↓… — zrzuty `atos2-tools/shots/world/menu-file.png`, `menu-info.png`;
* SELFTEST: `MKDIR=0 COPYTREE=0 RENAME=0 STAT=0 SIZE=839 COPY=0 TRASH=0 GONE=-577`
  (folder skopiowany z 4 plikami, zmiana nazwy, kopia pliku, kosz);
* FORMAT na obrazie wypełnionym 0x55: boot sektor odczytany z powrotem
  `60 38 "ATOS  " … 00 02 02 01 00` (BPB 720 KB), komunikat „QUICK FORMAT DONE”.

## Optymalizacja rozwijania menu (2026-10-29, rano)

Wzorem EmuTOS (`aes/gemmnlib.c: menu_sr()` → `bb_save/bb_restore`) i MagiC
(`KERNEL/AES/SRC/AESMAIN.S`): piksele pod listą są **zapisywane** przed jej
narysowaniem i **odtwarzane** przy zamknięciu — jedna kopia prostokąta.

* nowe elementy listy rysowania `GUI_SAVE` / `GUI_RESTORE` (include/gui_draw.h),
  w jądrze `kgfx_rect_save/kgfx_rect_restore` (kopiowanie długimi słowami; w
  trybach planarnych całe 16-pikselowe grupy wszystkich płaszczyzn, więc wynik
  jest dokładny w każdej głębi);
* zamknięcie menu, przełączenie na sąsiednie (←/→ albo klik w inny tytuł) i
  wybór pozycji **nie przemalowują już pulpitu** (wcześniej: cała tapeta
  800×600 + wszystkie ikony + przesłanie 480 KB do ET4000 za każdym razem);
* nakładka (overlay) jest deklarowana raz przy otwarciu; strzałki odświeżają
  tylko listę;
* tapeta-obraz w skali 1:1 kopiowana wierszami (długie słowa) zamiast piksel po
  pikselu przez tablicę skalowania; kopia nakładki w kompozytorze też długimi
  słowami.

Pomiar w Hatari (13 akcji menu: otwórz, 3× przełącz, zamknij, …):
do karty poszło **196 KB** łącznie (`kdbg_flush_words`), czyli ok. 15 KB na
akcję; wcześniej każde zamknięcie/przełączenie wysyłało cały ekran (480 KB) —
ok. **25× mniej** danych przez szynę do ET4000, a CPU nie rysuje tapety i ikon.

## My Atari: szybkosc i gubione kliki (29.10)

Przyczyny:
- Petla pulpitu robila polling wygladu (gfx 49 + 3x GFX_THEME = 4 synchroniczne
  wywolania GFX) przy KAZDEJ wiadomosci, takze przy kazdym ruchu myszy.  Wejscie
  kolejkowalo sie za tym; kliki przychodzily z opoznieniem, a dwuklik (liczony
  od chwili obslugi) wypadal poza DBL_TICKS - "nie lapie klikniecia".
  Teraz polling co 0,5 s (look_next).
- Kazdy klik w wiersz = pelne fb_paint (FILL calego okna, kolumna z kolorowymi
  ikonami, paski, wszystkie wiersze) i flush calego okna.  Teraz fb_paint_sel()
  rysuje tylko stary i nowy wiersz.
- Dwuklik liczony z ev_tick (znacznik jadra z chwili nacisniecia), nie z hires()
  w chwili obslugi.
- Klik w dysk/skrot: fb_open_at malowal, a wywolujacy malowal drugi raz; oprocz
  tego za kazdym razem deklarowal od nowa okno i tytul (GFX_WINDOW + 21), co
  przebudowywalo cala ramke.  Teraz jedno malowanie, deklaracja tylko gdy okno
  zamkniete albo zmienil sie rozmiar/tytul.

### Zaciecie ~0,1 s po pierwszym kliku (29.10, druga runda)

Pomiar w Hatari (wstrzykniecie kursora przez debugger: ksess_mx/ksess_my,
`m:X,Y` i `dbl` w work/.keys; liczniki kdbg_recompose_cycles / kdbg_deco_cycles
w jednostkach hires, 12288/s):

| zmiana katalogu w My Atari | przed | po |
|---|---|---|
| chrom okien (deco)        | 442 (36 ms) | 164 (13 ms) |
| kompozycja (recompose)    | 542 (44 ms) | 446 (36 ms) |

- Klik w ikone pulpitu robil pelne paint(): czyszczenie wszystkich komorek
  tapeta + pasek gorny -> prostokat uszkodzenia ~800x500, kursor stal.  Teraz
  paint_hover(stara,nowa) - tylko dwie komorki.
- deco_text: szybka sciezka - glif w calosci w jednym widocznym prostokacie
  pisany wprost do bufora (wczesniej deco_hit() na kazdy piksel tytulu).
- wm_copy_rect 8 bpp: przy roznej fazie wyrownania zrodla i celu kopiowal
  bajt po bajcie (petla wyrownania nigdy sie nie konczyla).  Na 68020+
  (wm_blit_misaligned_ok, ustawiane w kernel_main) kopiuje dlugimi slowami.
- Kolumna boczna My Atari (ikony dyskow/folderow) malowana tylko przy zmianie
  podswietlenia lub rozmiaru (fb_side_painted).
- Usuniete testy F1..F5 (script_*) z pulpitu - miejsce w budzecie 32 KB.

### Zwiecha ~0,5 s przy dwukliku (wejscie do katalogu) - 29.10, trzecia runda

Nowe liczniki jadra (hires, 12288/s): kdbg_batch_cyc/_n/_max (rysowanie
batcha), kdbg_kind_cyc[16]/kdbg_kind_n[16] (koszt wg rodzaju elementu),
kdbg_dir_cyc/_n/_max (wywolanie 52, odczyt katalogu).  Pomiar zmiany katalogu
w My Atari:

| element | przed | po |
|---|---|---|
| odczyt katalogu (call 52) | 1 ms | 1 ms |
| batch razem | 235 ms | 57 ms |
| 5 ikon GUI_ICON_RGB | 130 ms | 15 ms |
| FILL | 38 ms | 21 ms |
| ikony pulpitu przy starcie (13) | 405 ms | 56 ms |

- kgfx_icon_color: 3 mnozenia 32-bit (wywolania __mulsi3 w buildzie -m68000)
  + wywolanie funkcji NA KAZDY PIKSEL.  Teraz wskazniki wierszy przesuwane
  dodawaniem, etykieta tez.
- mark_dirty() przy rysowaniu w powierzchnie okna WM: wspolrzedne okna
  traktowane jak ekranowe -> 16 wpisow span na kazdy glif i zbedny flush
  lewego gornego rogu ekranu do ET4000.  kgfx_offscreen=1 na czas batcha do
  powierzchni (kernel_exception.c) - uszkodzenie zglasza kompozytor.
- chunky_span: petla rozwinieta x4.
- work/.mkaurora: obraz AURORA budowany na Macu przez watcher (kopiowanie
  800 MB przez montowanie w VM bylo za wolne).

## Optymalizacja srodowiska pulpitu (29.10, runda 4)

Nowe liczniki: kdbg_vflush_cyc/_max, kdbg_vring[16] (ostatnie 16 flushy z
praca: hi16 = hires, lo16 = slowa/16), kdbg_vbench[4] (jednorazowy pomiar
szyny: 32768 odczytow long z front, 32768 z cienia, 8192 zapisow long do
karty), kdbg_rt_cyc/_n/_max (opoznienie zapytanie->odpowiedz miedzy
procesami).  Pomiar w Hatari, 68030/32 MHz, ET4000 800x600x8:

| | przed | po |
|---|---|---|
| pelny flush ekranu (start) | 354 ms | 160 ms |
| flush przy zmianie katalogu (105K slow skanowanych) | 95 ms | 71 ms |
| flush przy otwarciu My Atari (132K slow) | 222 ms | 196 ms |
| szyna: 32K odczytow front / cien / 8K zapisow karty | | 6 / 10-29 / 7 ms |

- kvideo_flush (8 bpp, big-endian): wskazniki zamiast indeksow, cztery pary
  slow porownywane naraz; wczesniej mnozenie y*maxw na kazda pare slow.
- icon_blit(): wspolna szybka sciezka ikon kolorowych dla pulpitu, kolumny
  My Atari i DOCKU (kgfx_icon_small_draw mial te sama petle z mnozeniami
  na piksel - kazda zmiana podswietlenia w docku).

Co zostaje (nie ruszone celowo):
- Przy otwarciu okna dominuje zapis nowych pikseli do ET4000 (~0,2 s dla
  okna 552x380).  To przepustowosc karty; cien juz pomija niezmienione slowa.
- Cache danych 68030 jest wylaczony (CACR=0x11, tylko cache instrukcji).
  Wlaczenie przyspieszyloby wszystko po stronie CPU 2-3x, ale wymaga
  rozstrzygniecia spojnosci z DMA (dyskietka/ACSI/IDE w ST-RAM), VRAM i IO -
  na TF536 bez MMU nie da sie tego zrobic bez testu na sprzecie.
