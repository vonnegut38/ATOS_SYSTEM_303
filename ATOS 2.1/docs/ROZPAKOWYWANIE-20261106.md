# Rozpakowywanie archiwów (UNPACK.APP, UNRAR.APP) — 06.11.2026

Dwuklik w pliku archiwum w oknie plików (My Atari, foldery) otwiera okno
**UNPACK ARCHIVE?**: nazwa i typ archiwum, liczba plików/folderów, rozmiar
po rozpakowaniu oraz pole **UNPACK TO** z proponowanym folderem docelowym.

* **UNPACK** – rozpakuj do folderu z pola (można go poprawić z klawiatury;
  domyślnie nowy folder o nazwie archiwum, a gdy całe archiwum leży w jednym
  folderze – obok archiwum),
* **HERE** – rozpakuj obok archiwum,
* **CANCEL** / Esc – nic nie rób.

Gdy pliki już istnieją, pada pytanie **REPLACE / KEEP OLD / CANCEL**.
W trakcie widać „UNPACKING n / N” i nazwę pliku, przycisk STOP przerywa.
Na końcu podsumowanie (pliki, pominięte, błędy, czas).

## Formaty

| Format | Metody |
|---|---|
| ZIP | stored, deflate (bez ZIP64 i szyfrowania) |
| GZ, TGZ, TAR | deflate; TAR: ustar, GNU long names |
| LZH / LHA | nagłówki 0/1/2; -lh0- -lh1- -lh4- -lh5- -lh6- -lh7- -lz4- |
| ARC | 1/2 stored, 3 packed, 4 squeezed, 8 crunched, 9 squashed (5-7 nie) |
| ZOO | 0 stored, 1 LZW, 2 lh5 |
| MSA, ST | obraz dyskietki → pliki z FAT12 |
| RAR | 1.5–5 przez dmc_unrar (bez wolumenów, haseł, linków); PPMd do 12 MB |

Nazwy są zamieniane na 8.3 (wielkie litery, niedozwolone znaki → `_`),
spójnie dla całego folderu; kolizje dostają `~1`..`~9`.  Ścieżka docelowa
max 63 znaki (ograniczenie jądra) – dłuższe są pomijane i liczone jako błąd.
Sumy kontrolne (CRC32/CRC16) są sprawdzane, uszkodzone pliki pomijane.

## Budowa

* `system/unpack/` – dekodery (własne: up_inflate, up_zip, up_lzh, up_arc,
  up_msa) + okno `unpack.c`.  UNPACK.APP: zwykła aplikacja -mpcrel (31.9 KB,
  blisko limitu 32 KB adresowania PC-względnego 68000!).
* UNRAR.APP: `dmc_unrar.c` (GPL v2+, https://github.com/DrMcCoy/dmc_unrar,
  licencja w `DMC_UNRAR_COPYING.txt`) + ten sam `unpack.c` z `-DUP_RAR_ONLY`.
  Za duży na -mpcrel, więc to pierwsza aplikacja **samorelokująca się**:
  link pod 0, `tools/mk_reloc.py` dopisuje listę słów 32-bit (`.reloc_table`),
  `unrar_runtime.S` dodaje adres ładowania przed startem (`linker/app-reloc.ld`,
  dwa przebiegi linkera, `cmp` pilnuje, że lista się nie zmieniła).
* Pamięć: jeden blok jądra (proces ma tylko 8) do 16 MB TT-RAM, w nim własny
  alokator.
* Jądro: „open with” w SYS_SPAWN_ASYNC (`open_with()` w kernel_exception.c) –
  start pliku .ZIP/.LZH/.LHA/.ARC/.ZOO/.MSA/.ST/.TAR/.TGZ/.GZ uruchamia
  UNPACK.APP, .RAR – UNRAR.APP, z pełną ścieżką jako argumentem.  Pulpit
  (32 KB, bez miejsca) po prostu startuje każdy plik.
* kfat_save_path zapisuje pełne sektory prosto z bufora (do 8 naraz) zamiast
  pętli bajtowej (zapis 1.5 MB: wyraźnie szybciej).

## Testy

Dekodery sprawdzone na hoście (archiwa z lha, arc 5.21, zoo 2.10, zip, tar,
pliki testowe rarfile) i fuzzingiem z ASan (bez błędów).  W Hatari (obraz
kopii): ZIP, TGZ, LZH, ARC, ZOO, MSA (HERE), RAR3 – sumy MD5 zgodne
z oryginałami.  Czas w Hatari dla ~2 MB danych: 55–80 s.
