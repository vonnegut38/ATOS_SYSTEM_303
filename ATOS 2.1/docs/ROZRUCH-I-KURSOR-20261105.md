# Rozruch i kursor - pomiary i optymalizacje (2026-11-05)

Pomiary w Hatari (Mega ST + TF536 68030/32 MHz, 4+64 MB, ET4000 800x600x8,
bez dokładności cyklowej), kopia ATOS_AKTUALNY/ATOS.img.  Narzędzia:
work/bootprof.py (próbki PC co ~50 ms + zrzut co 1 s), work/pcmap.py
(przypisanie do symboli jądra i BIOS), work/curlat.py (liczniki jądra).

## Rozruch: ~43 s -> ~24 s do gotowego pulpitu

| faza (przed) | czas | przyczyna | zmiana |
|---|---|---|---|
| logo BIOS | 4 s | ide_detect: 4 próby z opóźnieniem dla nieistniejącego dysku slave | brak urządzenia (status 00/FF) = koniec od razu (hw/ide.c) |
| LOADING KERNEL.SYS | 3 s | load_image: kopiowanie bajtami, łańcuch FAT czytany z dysku 3x na klaster | pamięć sektora FAT w fat_next, kopiowanie słowami (loader/bootstage.c) |
| SHELL.SYS + ICONS.DAT | 9+3 s | icons_lzss: dekompresja bajt po bajcie z testami granic | szybka ścieżka grup po 8 elementów (system/kernel_graphics.c) |
| LOADING DESKTOP.APP | 17 s | read_fat_entry kopiował cały sektor FAT z bufora bloków dla KAŻDEGO klastra (mapa TOSDISK.IMG) | własny sektor FAT unieważniany licznikiem zapisów (kernel_fat.c, kernel_block.c) |
| wczytywanie plików | - | po jednym sektorze, kopiowanie bajtami | przebiegi do 8 sektorów prosto do celu, kopiowanie long (kernel_fat.c) |

Zostaje: menu BIOS (ok. 2 s, celowo - czas na klawisz), sprawdzanie sumy ROM
(0,5 s), STARTING DESKTOP (ok. 4 s: PNG ikon, pierwsze rysowanie).

## Kursor i pulpit

Kursor: WM odświeża go w każdym takcie (~143/s, po zmianie ~300/s), flush to
~250 słów na ruch - opóźnienie kilka ms, bez zmian potrzebnych.

Świat TOS (EmuTOS dla programów TOS w oknie) dostawał w każdym obiegu pętli
głównej cały przydział do następnego taktu zegara (~48/s, za każdym razem
4 kopie strony 0), także gdy nic w nim nie działało.  Teraz, gdy agent
uruchamiania nasłuchuje, żaden program nie działa i okno świata jest zamknięte,
świat dostaje co 8. przydział (system/world.c).  Wynik: takty WM 143/s ->
303/s, przydziały aplikacji (yield) ~95/s -> ~175/s.  Program TOS (SYSINFO
przez \SYSTEM\WORLD.RUN) startuje i działa jak przedtem; Stardust (tryb ST)
też.

Kopie przed zmianą: ATOS_AKTUALNY/BIOS-przed-boot-20261105.bin,
ATOS_AKTUALNY/ATOS-przed-boot-20261105.img.
