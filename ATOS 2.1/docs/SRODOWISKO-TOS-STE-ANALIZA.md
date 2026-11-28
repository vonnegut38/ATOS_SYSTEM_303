# Środowisko uruchomieniowe TOS/STE w ATOS — analiza i plan uniwersalizacji

Stan: 27.11.2026, commit `c8c253f`. Cel: programy TOS/STE mają działać dzięki
temu, że środowisko zachowuje się jak prawdziwy ST/STE, a nie dzięki kodowi
dopisywanemu pod konkretny tytuł.

## 1. Trzy środowiska TOS (stan faktyczny)

| Środowisko | Gdzie | Kiedy używane | TOS / AES / VDI |
|---|---|---|---|
| Tryb pełnoekranowy (gry, dema) | `st_excl.c`, `st_mirror*.c`, RAM-TOS `STTOS.IMG` | profil skanu `.PRG` = ST/STE, `TOS.CFG`, `.SLV` | EmuTOS bez GEM w TT-RAM + lustro Shifter→ET4000 |
| „Świat” — EmuTOS w oknie | `world.c` (`MACHINE_ATOS_THREAD`) | domyślnie programy okienkowe/GEM | pełny EmuTOS (GEMDOS, AES, VDI) |
| Persona T1 | `tos_prg.c`, `tos_vdi.c` | tylko gdy „świat” niedostępny | własny szkielet AES/VDI (zamrożony) |

Wniosek: zarzuty DeepSeeka o brakujące AES/VDI dotyczą tylko persony T1,
czyli ścieżki zapasowej. Decyzja „wpiąć AES/VDI EmuTOS” jest już
zrealizowana w „świecie”.

## 2. Czy kod jest pisany „pod program”?

Nie w kodzie: w `st_mirror.c`, `st_excl.c`, `world.c`, `tos_prg.c` nie ma
rozgałęzień zależnych od nazwy programu (nazwy gier są tylko w komentarzach
jako przykłady). Dotychczasowe poprawki były ogólnymi brakami sprzętu STE:
zdarzenia Timera A z DMA (Techno), licznik obrazu przy Timerze B (Dynamite),
początek TPA ≥ 64 KB (SUNNY). Pod konkretny program są tylko **dane**:
plik `.SLV` (MODE / PATCH / CACHE), zapisywany też automatycznie.

Problem leży w **metodzie**: każdy nowy program odkrywa kolejną różnicę
środowiska, więc naprawiamy je po jednej, po fakcie.

## 3. Pomiar: co odróżnia nas od prawdziwego STE

Odniesienie: Hatari `--machine ste`, ten sam EmuTOS (`etos256us.img`,
czyli ROM pod 0xE00000), procesor 68000 **i 68030**.

| Program | STE + EmuTOS, 68030 | ATOS tryb gry |
|---|---|---|
| Jungle | działa | skok pod adres 0 (stos SSP 0x03843C0A, A1 0x0383F3FE — adresy RAM-TOS w TT-RAM) |
| Utopos | działa | niebieski ekran ze śmieciami |
| SUNNY | działa | czarny ekran (efekty rastrowe) |
| Electro | — | bus error: odczyt 0xE7B388 (D0 = 0xE03388 — obszar ROM STE) |

68030 nie jest przyczyną (w odniesieniu na 68030 działa). Przyczyną są
różnice środowiska. Najważniejsze z kodu (`st_excl.c`, drzewo PMMU):

1. **TOS nie leży tam, gdzie na STE.** RAM-TOS jest linkowany pod 0x03800000
   (TT-RAM): kod, zmienne i stos superwizora. `sysbase`, wektory TRAP,
   tablice Line-A wskazują na adresy 32-bitowe, niemożliwe na STE. Programy
   zakładające 24 bity (bajt flag w górnym bajcie wskaźnika, `and.l #$FFFFFF`,
   kopiowanie stosu/ramek TOS) dostają złe adresy.
2. **Pusty ROM STE.** 0xFC0000–0xFEFFFF zwraca zera (obejście z czasów Rick),
   ale 0xE00000–0xEFFFFF przechodzi na pustą magistralę Mega ST → bus error
   (Electro czyta ROM pod 0xE0xxxx).
3. **Lustro 24-bitowe jest niepełne.** Górne bajty 0x01…0x04 adresu wskazują
   TT-RAM (tam działa RAM-TOS i blob), a nie lustro 0x00xxxxxx jak na STE.
4. **Rejestry zależne od czasu są próbkowane raz na VBL.** Licznik obrazu
   (strona 0xFF8200 nie jest pułapkowana — Hatari zapętla się na MOVEM do
   palety), licznik DMA, końce ramek DMA (Timer A, GPIP7) — wszystko liczone
   przy VBL, a nie w chwili odczytu. Techno i Dynamite to dwa przypadki tej
   samej klasy.
5. **Brakujące wejścia STE.** Joypady (0xFF9200) to strona RAM z 0xFF — gry
   tylko na joypad nie reagują. GPIP7 (DMA/mono) nie jest emulowany.
6. **Granice fizyczne lustra.** Overscan/sync-scroll i efekty liczone w
   cyklach procesora nie przejdą przez lustro ET4000 — to trzeba wykrywać i
   uczciwie zgłaszać, nie łatać.

## 4. Plan: środowisko „jak STE”, nie poprawki pod programy

**Etap 1 — TOS jak na STE (największy efekt, jedna zmiana dla wszystkich).**
Zbudować RAM-TOS jako zwykły obraz ROM EmuTOS dla 0xE00000 (EmuTOS ma tę
konfigurację: `ROM_ORIGIN 0x00e00000`) i w trybie gry zmapować go przez PMMU
pod 0xE00000, tylko do odczytu. Zmienne i stosy TOS — w dolnym ST-RAM jak na
STE (TPA i tak zaczyna się od 64 KB). Skutek: `sysbase` = 0xE00000, wektory,
Line-A i stosy w 24 bitach, odczyty ROM zwracają prawdziwy kod TOS. To jest
dokładnie środowisko, w którym Jungle/Utopos/SUNNY działają w odniesieniu.
Przy okazji: obszar 0xE40000–0xEFFFFF czytany jako zera (jak 0xFC0000).

**Etap 2 — porównywarka zamiast ręcznego śledzenia.** Narzędzie, które dla
listy darmowych programów STE uruchamia: (a) odniesienie STE+EmuTOS 68030,
(b) ATOS tryb gry — i porównuje: panic/bus error, PC poza programem/TOS,
podobieństwo zrzutów ekranu w czasie, ruch dźwięku DMA. Do tego **dziennik
dostępów w blobie**: każdy bus error (adres, PC), zapis do nieobsłużonego
rejestru, odczyt licznika obrazu/DMA w pętli. Wynik: lista brakujących
funkcji środowiska posortowana według liczby programów, których dotyczy.

**Etap 3 — rejestry zależne od czasu liczone na żądanie.**
- Licznik DMA (strona 0xFF8900 jest już pułapkowana): odczyt zwraca pozycję
  policzoną z czasu od startu ramki, nie wartość z ostatniego VBL.
- Zdarzenia Timera A / GPIP7: gdy program ustawi Timer A w trybie zliczania,
  prawdziwy Timer A Mega ST (jego wejście TAI i tak jest niepodłączone)
  przełączyć w tryb opóźnienia o okresie ramki DMA — przerwanie przychodzi
  we właściwej chwili zamiast serii przy VBL.
- Licznik obrazu: odświeżanie w każdym punkcie wejścia bloba (VBL, Timer B,
  HBL, NMI) — pełna pułapka strony 0xFF8200 dopiero po sprawdzeniu kosztu na
  prawdziwym 68030 (problem z MOVEM dotyczy Hatari).

**Etap 4 — wejścia STE.** Joypad A z joysticka portu 1 (opcja w `.SLV`),
GPIP7 jak na STE kolorowym.

**Etap 5 — TOS w oknie: jedna ścieżka.** „Świat” (pełny EmuTOS) jako jedyna
ścieżka dla programów okienkowych; persona T1 tylko jako komunikat „świat
niedostępny”, bez dalszego rozwoju. Zamyka listę braków AES/VDI z analizy
DeepSeeka bez pisania własnego AES.

## 5. Co zostaje poza zakresem

- Efekty zależne od cykli procesora (overscan, sync-scroll, rastery
  w pętli liczonej taktami 68000) — lustro ich nie odtworzy; wykrywać
  i zgłaszać w `.SLV` („wymaga prawdziwego STE”).
- Programy komercyjne/łamane — nie testujemy ich; zestaw testowy tylko
  freeware/PD/dema.

## 6. Kolejność i kryterium sukcesu

1. Etap 1 → ponowny przebieg 7 dem STE z `dl_ste` (oczekiwane: Electro bez
   bus error, Jungle bez skoku pod 0), bez regresji Boing/Techno/Dynamite,
   SOUNDOFF, FASTER, test dymny.
2. Etap 2 → zestaw ≥ 20 darmowych programów STE z wynikiem porównania;
   każdy kolejny brak środowiska wchodzi jako ogólna funkcja + wiersz testu.

## 7. Wynik etapu 1a (27.11.2026)

Zrobione: zmienne i stosy RAM-TOS w dolnym ST-RAM (BSS 0x2140-0xFF34,
`ASSERT` w `emutos.ld` pilnuje granicy 64 KB), kopia obrazu TOS do odczytu
pod 0xE00000-0xE3FFFF, zera do 0xEFFFFF. Kod RAM-TOS nadal w TT-RAM: w trybie
STE pobieranie instrukcji z bloku 0x00 omija drzewo PMMU (TT0, strony 256 B),
więc kod pod 0xE00000 wymaga cienia SDRAM karty ATOS030 (okno `tos_win`) —
etap 1b, po dodaniu cienia do modelu karty w Hatari.

| Program | Przed | Po 1a | Wniosek |
|---|---|---|---|
| SUNNY | dźwięk stoi (4 pakiety) | dźwięk płynie (1042 pakiety), obraz czarny | obraz = rastry (granica lustra) |
| Utopos | niebieskie śmieci | widać ekran startowy EmuTOS, dźwięk gra | lustro nie śledzi ekranu programu — do diagnozy (etap 2) |
| Jungle | skok pod 0 | skok pod 0 w trybie użytkownika, przy rejestrach DMA (A0=$FFFF8910); A1 już w ST-RAM | inna przyczyna — kandydat etapu 3 (licznik DMA) |
| Electro | bus error 0xE7B388 | to **zapis** do obszaru ROM (SSW RW=0) | na czystym STE też się nie uruchamia — poza zakresem |
| Boing, Techno, Dynamite | działają | bez zmian | — |

Regresja: test dymny 46/46 (z FASTER i ESC ESC), SOUNDOFF przez SPI 115/0.
Dalej: etap 2 (dziennik dostępów w blobie + porównywarka) zamiast zgadywania
przyczyn Jungle i Utopos.

## 8. Etap 2 — dziennik i porównywarka (27.11.2026)

Narzędzie: `tools/compat` (wzorzec Hatari STE 68030 + EmuTOS ROM vs ATOS).
Dziennik w blobie: błędy magistrali (adres, PC, SSW, licznik), dostępy do
rejestrów 0xFF89xx (odczyty/zapisy na bajt), dostępy poza rejestrami STE,
odtworzone pułapki (ślad po instrukcji, który nie przyszedł).

Pierwsze ogólne znalezisko: **strona DMA była zwykłym RAM-em**. EmuTOS przy
starcie wykrywa dźwięk Falcona odczytem 0xFF8943 (`gpx_data_port`) — RAM go
„miał”, więc EmuTOS ustawiał `has_falcon_dmasound`, wyłączał mikroprzewód i
zgłaszał programom Falcona. Teraz strona zachowuje się jak w STE (puste bajty
0xFF, od 0x40 bus error) — EmuTOS widzi STE, Jungle nie dotyka już rejestrów
Falcona (0xFF8930-39).

Drugie: przy zmianie struktury stanu `st_excl.o` nie przebudowywał się
(brak zależności w Makefile) — nowe pola leżały poza alokacją. Naprawione.

Jungle nadal kończy się skokiem pod 0: procedura ustawiająca dźwięk wykonuje
się drugi raz, już w trybie użytkownika, i jej `rts` zdejmuje 0 ze stosu.
Na STE dostęp do rejestrów i do 0-0x7FF w trybie użytkownika daje bus error
(GLUE); w ATOS drzewo PMMU tego nie wymusza. **Następny krok (ogólny):**
osobne drzewo dla trybu użytkownika (TC.SRE, CRP/SRP) z rejestrami I/O i
dolnymi 2 KB jako nieważnymi — błąd magistrali w trybie użytkownika jak na ST.

Stan 7 dem: Boing, Techno, Dynamite OK (obraz w ruchu, dźwięk); Utopos i
SUNNY grają dźwięk, ale obraz stoi (rastry / adres ekranu — do zbadania
dziennikiem); Jungle jak wyżej; Electro — bus error na zapisie do ROM, na
wzorcu też nie startuje.

## 9. Etap 2b — ochrona trybu użytkownika i korzeń dysku (28.11.2026)

**Ochrona jak na ST.** Tryb STE dostaje drugie drzewo PMMU dla trybu
użytkownika (CRP, TC.SRE; drzewo nadzorcy w SRP, params+0xF8). Różni się tylko
tym, że 0-0x7FF (strony 256 B) i cały blok 0xFF8000 oraz rejestry karty są
nieważne — dostęp w trybie użytkownika daje bus error, który lustro przekazuje
programowi (nie traktuje go jak pułapki rejestru STE). Licznik w dzienniku:
`user_be_n` (7 dem: 0 — żaden nie robi tego legalnie).

**Korzeń dysku = katalog programu.** Analiza Jungle (z ochroną błąd stał się
widoczny: zapis 0xFF8921 w trybie użytkownika): `BOOT.PRG` robi Super, intro,
Super z powrotem, `Fopen("\azed.prg")`, wczytuje grę na miejsce intra i skacze
tam. W ATOS program leży w `C:\GAMES\JUNGLE`, więc `\azed.prg` nie istniał,
nic się nie wczytało, a skok trafił znowu w intro — już w trybie użytkownika.
Programy z dyskietek zakładają, że są w korzeniu. RAM-TOS (bdos/fsdir.c,
ATOS_EXCL) traktuje teraz katalog programu jako korzeń dysku: ścieżki od `\`,
`Dgetpath` i `..` w korzeniu. Program uruchamiany jest po samej nazwie.

Wynik: Jungle wczytuje grę (AZED.PRG), gra dźwięk, bez paniki; zatrzymuje się
jednak na ekranie z napisami/menu, którego wzorzec nie pokazuje — do zbadania.
Pozostałe dema bez zmian; smoke 46/46.

## 10. Podsystem ST/STE jako osobne pliki (28.11.2026)

Cel: tryb gry nie jest częścią jądra — ładuje się tylko, gdy startuje
program ST/STE, i można go aktualizować bez przebudowy `KERNEL.SYS`.

Krok 1 (zrobiony): lustro to `\SYSTEM\STMIRROR.BIN` (wcześniej `.incbin` w
jądrze). Nagłówek +56: `ST_MIRROR_ABI`, +60: rozmiar `st_mirror_state_t`
z kompilacji lustra — jądro przydziela tyle, więc nowe pola dopisane na końcu
stanu nie wymagają nowego jądra. Zmiana offsetów wejść albo pól, których
dotyka jądro = podbicie ABI; niezgodny plik → błąd (-66), brak pliku → -33
(automatyczny wybór wraca do okna).

Krok 2 (zrobiony, ABI 2): przygotowanie trybu (`system/st_setup.c`) jest
w module razem z lustrem; wejście `+64` (`st_setup`). Jądro (`st_excl.c`)
wczytuje plik do TT-RAM, sprawdza znacznik i ABI, czyści cache i wywołuje
moduł z tabelą `st_kops_t` (`include/st_kops.h`: pamięć, pliki, tryb karty,
paleta, okna, przerwania, dźwięk, sonda karty, `g_tt`, łatki SLV, wyniki
ostatniego uruchomienia, zmienne diagnostyczne). Nowe pozycje tabeli tylko na
końcu (moduł czyta `size`). W jądrze zostały: loader, sonda ATOS030, łatki
SLV (`world.c`) i `g_excl_learned`. Moduł kompilowany `-mpcrel`, linkowany
od 0 — sprawdzone: jedyne relokacje bezwzględne to dwie stałe nagłówka.
Rozmiary: `KERNEL.SYS` 296 476 B (z 319 528), `STMIRROR.BIN` 23 740 B.
Testy: Boing/Techno/Jungle bez zmian, powrót do ATOS bez resetu (program
kończący się sam, `tools/compat/resume_test.py`), brak pliku → okno.

