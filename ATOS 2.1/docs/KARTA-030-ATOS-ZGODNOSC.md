# Karta turbo 030 ATOS — wymagania zgodności z grami i demami ST/STE

Stan: 2026-11-13. Dokument dla projektu karty (równolegle z systemem).
Wnioski z prac nad trybem ST/STE w ATOS 2.1 (Mega ST + 68030, Hatari):
`docs/TRYB-ST.md`, `docs/BETA2-CZYTAJ.TXT` (pliki SLV, ATOS Sound).

## 1. Skąd te wymagania

Mega ST nie ma układów STE (dźwięk DMA, microwire/LMC1992, płynny przesuw,
paleta 4096, joypady). ATOS udaje je dziś programowo:

- rejestry STE to **strony RAM** podstawione przez PMMU 68030 (`st_excl.c`);
  lustro (`st_mirror.c`) raz na klatkę przenosi je na prawdziwy Shifter
  i na kartę grafiki;
- strona DMA dźwięku `$FF8900` działa przez **pułapkę MMU** (dostęp →
  wyjątek → obsługa → powtórzenie instrukcji), więc microwire „rusza się”
  także przy wyłączonych przerwaniach;
- dźwięk DMA idzie do **ATOS Sound (ESP32)** protokołem ASND v1 — co 3
  klatki bufor programu staje się próbką PCM zaplanowaną na zegarze
  koprocesora.

Granice, na które trafiliśmy (Sea of Colour, DHS 2015):

1. Program, który **zablokuje wszystkie przerwania** i kręci się w pętli na
   rejestrze, którego nie da się udać, zatrzymuje system na zawsze — żaden kod
   ATOS się nie wykona (ani ESC ESC/Alt+F4, ani nauka pliku SLV).
2. Pułapka MMU na **stronie obrazu** (`$FF8200`: licznik obrazu + paleta)
   zawiesza Hatari (MOVEM do palety); strona jest za „gęsta”, by ją łapać
   wyjątkami — licznik obrazu w trybie STE ma wartość z ostatniego VBL.
3. Efekty liczone **co do cyklu 8 MHz** (overscan, rastry w linii, obrazy MPP)
   nie wyjdą na 68030 w żadnej konfiguracji.
4. Strumień PCM po protokole kosztuje CPU (CRC-32, kopiowanie, konwersja);
   w Hatari zajmował większość VBL, dopóki nie zmniejszyliśmy go 4×.

## 2. Wymagania (kolejność = priorytet)

### W1. NMI — strażnik (najważniejsze)

- Przerwanie poziomu 7 (autowektor 31) generowane przez kartę.
- Rejestr okresu (np. 1–255 klatek VSYNC albo licznik µs) + bit włączenia.
- Rejestr potwierdzenia (odczyt kasuje żądanie).
- Opcjonalnie: wyzwolenie programowe (zapis do rejestru → NMI w następnym
  cyklu) — do testów i do „zatrzymaj program na żądanie”.

Po co: jedyna droga, by ATOS odzyskał sterowanie od programu z IPL 7.
Zastosowania gotowe po stronie systemu: ESC ESC/Alt+F4 w każdej grze,
**nauka SLV** (wykrycie pętli czekania: ten sam PC w kolejnych NMI → łatka
zapisana do pliku), strażnik zawieszeń.

**Stan 15.11.2026:** zrobione w modelu. Hatari `--atos030 on` (binarka
`atari-030-port/hatari-src/build-card/src/hatari`) ma rejestry ID i strażnika
(mapa v0 w `KAMIENIE_MILOWE.md` projektu karty). ATOS w trybie wyłącznym
wykrywa kartę (`card030_probe_id`, `st_excl.c`), mapuje blok 0xF0 w PMMU,
ustawia wektor 31 na `nmi_entry` blobu i przy pierwszym VBL włącza
strażnika (2 klatki). `mirror_nmi()` czyta klawiaturę i pokazuje pytanie
o wyjście; wyjście Y wraca do ATOS jak zwykle.

### W2. Pułapki adresowe (bus monitor)

- 8 komparatorów: adres, maska (granulacja 1–2 bajty), R/W, rozmiar.
- Akcja na komparator: **BERR** (jak dziś MMU, ale bez stron 256 B) albo
  **NMI po zakończeniu cyklu** (dostęp się wykonuje, system dostaje
  informację).
- Zatrzask: adres, dane, R/W, FC ostatniego trafienia; licznik trafień.

Po co: zamiast pułapek MMU na całych stronach — np. tylko odczyt
`$FF8205–09` (licznik obrazu) bez łapania palety `$FF8240` z tej samej
strony. Omija problem nr 2 i zmniejsza koszt pułapek.

### W3. Blok rejestrów STE w logice karty (CPLD/FPGA)

Rejestry z prawdziwym zachowaniem, widziane pod adresami STE
(przechwytywane przez kartę, zanim cykl wyjdzie na szynę ST):

| Obszar | Zawartość | Zachowanie |
|---|---|---|
| `$FF8900–$FF8921` | DMA dźwięku: start, koniec, licznik, tryb, sterowanie | licznik **biegnie** w czasie rzeczywistym; pętla; koniec ramki → przerwanie |
| `$FF8922/$FF8924` | microwire: dane, maska | rejestr przesuwny 16 bit, 16 µs; maska obraca się i wraca; wartości LMC1992 czytelne dla ATOS |
| `$FF820D/$FF820F/$FF8264/$FF8265` | adres ekranu (młodszy bajt), szerokość linii, przesuw | zatrzaski czytane przez lustro (ATOS) |
| `$FF9200/$FF9202` | joypady | odczyt z portów rozszerzonych (jeśli będą na karcie) |

Dźwięk DMA:
- karta pobiera próbki z ST-RAM sama (bus master na szynie ST, arbitraż
  BR/BG/BGACK) **albo** z kolejki FIFO, którą ATOS wypełnia z VBL
  (prostsze; licznik nadal biegnie w karcie);
- wyjście **I2S do ESP32** (ATOS Sound) — koprocesor miksuje DMA z resztą
  dźwięku ATOS; nie wysyłamy PCM pakietami;
- koniec ramki DMA → przerwanie: na Mega ST wejście TAI MFP (jeśli da się je
  wyprowadzić) albo własny poziom przerwania karty z wektorem, który ATOS
  przekazuje programowi jako Timer A / GPIP7.

### W4. Podgląd zapisów palety i licznika obrazu

Sygnały VSYNC/HSYNC/DE: przewodami z GLUE Mega ST (piny 38/37/39) do złącza
`J_VID` karty — instrukcja montażu w projekcie karty, rozdział 4.3.

- FIFO zapisów do `$FF8240–$FF825F` ze znacznikiem linii obrazu
  (sygnały HSYNC/VSYNC, najlepiej DE, z płyty).
- Odczyt licznika linii przez ATOS.

Po co: lustro odtworzy rastry (zmiana palety co linię) na karcie grafiki
(tryb 256 kolorów już to umie dla pasm). Nie odtworzy zmian w środku linii.

### W5. Przełączenie na oryginalny 68000 (tryb 8 MHz)

**Odrzucone 14.11.2026:** karta nie będzie miała 68000. Programy liczone co
do cyklu pozostają poza zasięgiem; `MODE=68000` nie powstanie.

- Programowe oddanie szyny procesorowi na płycie (z resetem), powrót do 030
  przez reset/NMI.
- ATOS ustawia przed tym obraz z Shiftera (monitor ST) i zostawia w pamięci
  „wróć do ATOS”.
- W pliku SLV: `MODE=68000`.

Po co: jedyna droga dla programów liczonych co do cyklu (overscan, MPP,
synchronizacja z promieniem). Efektów STE nadal nie będzie — Mega ST to nie
STE — ale demo ST pójdzie jak na ST.

### W6. Pamięć podręczna i stany oczekiwania

- Wyłączanie cache/burst dla zakresów (np. ekran, kod samomodyfikujący się).
- Tryb „wolny”: stałe stany oczekiwania dla 030 (pętle opóźniające gier
  liczone na 8 MHz). Nie daje zgodności cyklowej, ale ratuje proste
  opóźnienia.

### W7. Łącze z koprocesorem ATOS Sound

- Szybkie łącze karta ↔ ESP32 (SPI/QSPI albo równoległe FIFO) zamiast
  NetUSBee: rejestr danych + statusy + przerwanie.
- Ten sam protokół ASND v1 (pakiety, CRC) — po stronie ATOS wystarczy
  podmienić funkcję transportu (`asnd_exchange` w `st_mirror.c`,
  `ksnd_*` w jądrze).
- Jeśli W3 da I2S, łącze przenosi tylko polecenia (próbki ładowane z
  wyprzedzeniem), nie strumień.

## 3. Rejestry karty (propozycja)

Poza przestrzenią 24-bitową ST, żeby programy ST ich nie dotknęły. Uwaga
(14.11): w projekcie P3 `0xFE00_0000–0xFECF_FFFF` to okno pamięci ISA, więc
blok musi leżeć w oknie rejestrów karty `0xF000_00xx` (FC=5, tylko
supervisor). Offsety poniżej są względne; plan wdrożenia na płytce:
`outputs/ATOS030-cpld-2x288/doc/KAMIENIE_MILOWE.md` w projekcie karty.

| Offset | Nazwa | Opis |
|---|---|---|
| `$00` | `ID` | identyfikator i wersja karty (odczyt) |
| `$04` | `NMI_CTL` | bit 0 włącz, bity 8–15 okres w klatkach |
| `$08` | `NMI_ACK` | odczyt: przyczyna (strażnik/pułapka/program), kasuje |
| `$0C` | `NMI_SOFT` | zapis: wywołaj NMI |
| `$20+16·n` | `TRAP_n` | adres, maska, warunki, akcja, licznik, zatrzask (n = 0..7) |
| `$A0` | `STE_CTL` | włączenie bloku STE (W3), źródło przerwania DMA |
| `$A4` | `DMA_FIFO` | zapis próbek (wariant z kolejką) |
| `$A8` | `LMC_VAL` | odczyt: master/lewy/prawy/bas/sopran |
| `$C0` | `PAL_FIFO` | odczyt zapisów palety: linia, indeks, kolor |
| `$C4` | `LINE` | bieżąca linia obrazu |
| `$D0` | `CPU_SEL` | przełączenie na 68000 (W5), z kluczem |
| `$E0` | `SND_LINK` | łącze z ESP32 (W7): dane / status |

Adresy i układ bitów do uzgodnienia z projektem płytki — ważne, żeby były
**stałe i wykrywalne** (rejestr `ID`), bo ATOS będzie z nich korzystał
warunkowo.

## 4. Co już jest gotowe po stronie ATOS

- Pliki SLV (tryb + łatki kodu, nauka przy pierwszym uruchomieniu, @adres) —
  W1 i W2 dołożą naukę pętli czekania.
- Pułapka MMU na stronie DMA, emulacja microwire — W3 ją zastąpi.
- Strumień DMA → ATOS Sound (ASND v1) — W3/W7 przeniosą go na I2S/łącze.
- Lustro z pasmami palety (tryb 256 kolorów) — W4 dostarczy dane z linii.
- Automatyczny wybór trybu (okno / ST / STE) — dojdzie `MODE=68000` (W5).

## 5. Kolejność proponowana dla płytki

1. W1 (NMI) i W2 (pułapki) — mała logika, największy zysk.
2. W5 (68000) — mała logika, otwiera dema liczone co do cyklu.
3. W3 (blok STE) z I2S do ESP32 — więcej logiki, pełny dźwięk STE.
4. W4 (podgląd palety) — wymaga sygnałów obrazu z płyty.
5. W6, W7 — do uzgodnienia razem z ESP32.
