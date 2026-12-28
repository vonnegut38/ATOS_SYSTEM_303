# ATOS 2.1 — cel sprzętowy (ustalone 2026-12-04)

## Wymagania
1. **Procesory: 68030 i 68040** (w tym 68LC040/EC040 bez FPU). Kod nie może
   zakładać 030 tam, gdzie chodzi o cache, MMU albo ramki wyjątków.
2. **68000: zamknięty.** Ostatnia wersja dla 68000 jest zamrożona w
   `../ATOS_68000_OSTATNIA_2026-12-04/` (`KERNEL0.SYS`); BIOS ładuje ją
   automatycznie na 68000/010.
3. **Karta Aramis 040** (64 MB ALT-RAM od `$01000000`, Flash, później PCI) —
   plan: `../PLAN-ARAMIS-040-STAGE1-20261204.md` (prowadzony z DeepSeek).
4. **Grafika i dźwięk mogą przyjść przez PCI** (np. Radeon, karty dźwiękowe
   przez ABI `_PCI`). Kompozytor i dźwięk nie mogą być na stałe związane z
   ET4000/VOFA ani z PSG — sterownik karty ma być wymienny.
5. Bez FPU w jądrze: jądro kompilowane `-m68020-60 -msoft-float`
   (Makefile, `KCPU`). Aplikacje, które chcą FPU, muszą sprawdzić jego obecność.

## Stan jądra pod 040 (przegląd 2026-12-04)

Gotowe / neutralne:
- Kod jądra: `-m68020-60 -msoft-float` — działa na 020/030/040/060.
- Szybkie pętle z 2026-12-04 (`movem.l`, `cmpm.l`/`dbne`, niewyrównany
  dostęp na 020+) — poprawne na 040.
- `kernel_image_cache_sync` (ładowanie modułów/programów) zna 040: `cpusha bc`.
- `movec vbr` — poprawne na 010+.

Zrobione 2026-12-05 (test `ATOS-040-TEST.command`, Hatari `--cpulevel 4`:
pulpit, `cpu_type=4`, kod jądra w ALT-RAM):
- BIOS (`diag/tests.c`, `boot/exception.S`): wykrywanie 040 także bez dostępu
  do rejestrów MMU (LC/EC040): `movec itt0` oraz bit 15 CACR. Wcześniej
  taki 040 był rozpoznawany jako **68020**.
- `system/kernel_entry.S`: na 040 kod jądra też idzie do ALT/TT-RAM, a po
  kopiowaniu `cpusha bc` (CACR zostaje taki, jak ustawił BIOS).
- `system/world.c`, `system/st_excl.c`: czyszczenie cache na 040 przez
  `cpusha bc` zamiast bitów CACR 030.

- Pełnoekranowy tryb ST (`st_excl_start`, mirror `st_mirror_entry.S` z
  PMOVE TC/CRP/TT0) działa tylko na 030; na innym CPU zwraca
  `ATOS_ERR_NEEDS_030` (pulpit: „ST MODE NEEDS A 68030”), a świat TOS
  przechodzi wtedy do okna.  Wcześniej na 040: PMOVE -> wyjątek line-F -> PANIC.

Do zrobienia:
- Ekran PANIC rysowany przez konsolę BIOS-u w trybie 8 bpp karty wychodzi
  nieczytelny (zrzut `work/atos-shots/crash040.png`) — konsola awaryjna
  powinna przełączać tryb albo pisać w trybie karty.
- Tryb ST na 040 (gry ST/STE): wymagałby wersji mirrora z MMU 040 (MOVEC
  TC/URP/SRP, ITT/DTT). Według planu Aramis gry zostają na 030.
- **D-cache 040 a urządzenia:** bez MMU obszar I/O (karta graficzna
  `$00C00000`, rejestry ST `$FF8000+`, później okna PCI) musi być
  niecache'owany — rejestry DTT0/DTT1 albo tablice MMU 040. Bufor ekranu w RAM
  (front/shadow) może być cache'owany, ale zapis na kartę nie.
  W Hatari robi to sam emulator (DTT0 = `$00FFA040`: cały obszar 24-bit
  bez cache dla danych); **BIOS Aramis musi ustawić DTT0/DTT1 sam** — dziś
  nikt w kodzie ich nie zapisuje.
- `system/world.c` (~1484) i `system/st_excl.c` (~163): czyszczenie cache przez
  `movec cacr` z bitami 030 (`0x0808`) — na 040 nic nie robi; potrzebne
  `cpusha bc`/`cinva bc` zależnie od `cpu_type`.
- Ramki wyjątków: obsługa błędu szyny i sondy (`probe_read`) zna ramki
  030 (format A/B); 040 ma ramkę **format 7** (access error) — inny układ
  i inny sposób wznowienia.
- MMU: `boot/mmu030.S` (PMOVE) — na 040 `mmu040.S` (MOVEC, strony 4K) albo
  ścieżka bez MMU (plan Aramis, etap 1: bez MMU + kopiowanie).

Grafika/dźwięk przez PCI — gdzie dziś jest związanie z kartą:
- `system/kernel_video.c`: `card` (apertura ET4000), `flush_row`
  porównuje cień i pisze słowami 16-bit do karty na ISA/MegaBus.
  Karta PCI (32-bit, liniowy framebuffer) potrzebuje własnej ścieżki
  wysyłki — ten plik powinien stać się jednym z „backendów”.
- `system/video_driver.c`, `video/et4000.c`, `system/vofa_*`: sterownik ET4000.
- Dźwięk: `system/kernel_audio.c` (PSG), `kernel_pcm.c`, `kernel_sound_nf*.c`.

## Testy
- `ATOS-PERF.command` — wydajność (Hatari 030 + VOFA).
- `ATOS-AB-TEST.command` — jądro A/B i powrót na `KERNEL.BAK`.
- `tools/st68k_check.sh` — 68000 uruchamia `KERNEL0.SYS`.
- `ATOS-040-TEST.command` (`tools/cpu040_check.py`) — rozruch na 68040 w
  Hatari; wynik `work/CPU040.TXT` (typ CPU z BIOS-u i jądra, gdzie działa
  kod jądra, zrzut ekranu). Uwaga: Hatari w tej konfiguracji emuluje 040 bez
  FPU i bez rejestrów MMU dostępnych przez MOVEC (jak LC/EC040).
