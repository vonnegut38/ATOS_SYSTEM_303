# ATOS 2.1 — system operacyjny dla Atari Mega ST z akceleratorem 68030 / 68040 / 68060

🇵🇱 Polski · 🇬🇧 [English](README.en.md)

**Wersja: 2.1-beta5 (1.01.2027)** · licencja GPL-2.0-or-later · sprzęt kart Aramis: CERN-OHL-S-2.0
([osobne repozytorium](https://github.com/vonnegut38/Aramis060))

ATOS to własny system dla Atari Mega ST z kartą procesorową: BIOS w ROM/Flash, jądro z
wielozadaniowością, kompozytor okien, pulpit w 256 kolorach, zestaw aplikacji, „świat TOS”
(EmuTOS uruchamiany w oknie lub na pełnym ekranie) do starych programów oraz – od tej wersji –
obsługa **szyny PCI** (karty graficzne Radeon/GeForce) na kartach **Aramis 040/060**. Beta4 i beta5 dodały
**sieć i pendrive przez NetUSBee, menedżer dysków, długie nazwy plików i przeglądarkę WebATOS**.

![Pulpit ATOS 2.1-beta3 na Aramis 060 + Radeon 9000](docs/zrzuty/10_pulpit_060_radeon.png)

> **Stan prac (1.01.2027):** system działa w emulatorze Hatari we wszystkich konfiguracjach
> opisanych niżej i był wcześniej uruchamiany na TF536. **Wersja z PCI (Aramis 060) jest
> sprawdzona tylko w emulatorze** – płytki Aramis są przed pierwszym zamówieniem.
> Sieć i przeglądarka nie były jeszcze sprawdzane na prawdziwym sprzęcie. **HTTPS wprost z Atari na
> 68030 działa niepewnie** (w emulatorze raz stronę ładuje, raz nie; na 68060 i przez proxy działa).
> To jest **beta**: przed podłączeniem dysku z danymi zrób kopię.

---

## Spis treści
1. [Zrzuty ekranu i zdjęcia](#zrzuty-ekranu-i-zdjęcia)
2. [Na czym to działa](#na-czym-to-działa)
3. [Jak to działa](#jak-to-działa)
4. [Wielozadaniowość](#wielozadaniowość) – jak działa i co trzeba dokończyć
5. [Postęp prac](#postęp-prac)
6. [Kompilacja](#kompilacja)
7. [Obraz dysku i karta CF/SD](#obraz-dysku-i-karta-cfsd)
8. [Pliki z peceta: pendrive i karty FAT32](#pliki-z-peceta-pendrive-i-karty-fat32)
9. [Menedżer dysków (DISKS)](#menedżer-dysków-disks)
10. [Sieć: NetUSBee i dysk N: (SMB)](#sieć-netusbee-i-dysk-n-smb)
11. [Przeglądarka WWW (WebATOS)](#przeglądarka-www-webatos)
12. [Uruchomienie](#uruchomienie) – z BIOS-em ATOS, z EmuTOS/TOS (restart), na karcie Aramis
13. [Konfiguracja](#konfiguracja)
14. [Uruchomienie w emulatorze Hatari](#uruchomienie-w-emulatorze-hatari)
15. [Struktura repozytorium i licencje](#struktura-repozytorium-i-licencje)

---

## Zrzuty ekranu i zdjęcia

### Nowości beta4 i beta5

| | |
|---|---|
| ![Pulpit 2.1-beta5 (68030 + ET4000) z ikonami Network, Disks i WWW](docs/zrzuty/16_pulpit_beta5.png)<br>Pulpit 2.1-beta5 (68030 + ET4000) z ikonami Network, Disks i WWW | ![WebATOS – strona startowa (68030)](docs/zrzuty/17_webatos_start.png)<br>WebATOS – strona startowa (68030) |
| ![WebATOS – karty, CSS i tabele](docs/zrzuty/18_webatos_css_tabele.png)<br>WebATOS – karty, CSS i tabele | ![WebATOS – obrazki GIF, PNG, JPEG](docs/zrzuty/19_webatos_obrazki.png)<br>WebATOS – obrazki GIF, PNG, JPEG |
| ![HTTPS wprost z Atari, emulacja 68060 (treść: Wikipedia, CC BY-SA 4.0)](docs/zrzuty/20_webatos_https_wikipedia.png)<br>HTTPS wprost z Atari, emulacja 68060 (treść: Wikipedia, CC BY-SA 4.0) | ![DISKS – menedżer dysków](docs/zrzuty/21_disks.png)<br>DISKS – menedżer dysków |
| ![NETWORK – ustawienia TCP/IP](docs/zrzuty/22_network.png)<br>NETWORK – ustawienia TCP/IP |![Strona główna onet.pl złożona przez proxy z kanałów RSS (1.01.2027; treść i zdjęcia © Onet, zrzut pokazuje działanie przeglądarki)](docs/zrzuty/23_webatos_portal.png)<br>Strona główna onet.pl złożona przez proxy z kanałów RSS (1.01.2027; treść i zdjęcia © Onet, zrzut pokazuje działanie przeglądarki) |
| ![Ta sama strona po przewinięciu: duży temat, lista i kafelki](docs/zrzuty/24_webatos_portal_kafelki.png)<br>Ta sama strona po przewinięciu: duży temat, lista i kafelki | |

### System i sprzęt

| | |
|---|---|
| ![Pulpit na 68030 + ET4000](docs/zrzuty/01_pulpit_030_et4000.png)<br>Pulpit, Mega ST + TF536 (68030) + ET4000, 800×600×256 | ![Okna plików](docs/zrzuty/02_okna_plikow.png)<br>Kilka okien plików naraz (My Atari, TOS) |
| ![Atari Commander](docs/zrzuty/03_atari_commander.png)<br>Atari Commander – dwupanelowy menedżer plików | ![Menedżer procesów](docs/zrzuty/04_menedzer_procesow.png)<br>Menedżer procesów (Task Manager) |
| ![Sysinfo 68030](docs/zrzuty/05_sysinfo_030.png)<br>Sysinfo na 68030 z ET4000 (VOFA) | ![Settings](docs/zrzuty/06_settings.png)<br>Ustawienia – tryby ekranu |
| ![Modplay](docs/zrzuty/07_modplay.png)<br>Modplay – odtwarzacz MOD/S3M/XM | ![Plasma](docs/zrzuty/08_plasma.png)<br>Demo Plasma w oknie |
| ![Arkanoid](docs/zrzuty/09_arkanoid.png)<br>Arkanoid – gra w oknie, 256 kolorów | ![Pulpit na 68060 + Radeon](docs/zrzuty/10_pulpit_060_radeon.png)<br>Pulpit na Aramis 060 + PCI Radeon 9000 |
| ![Sysinfo 68060 Radeon](docs/zrzuty/11_sysinfo_060_radeon9000.png)<br>Sysinfo: Motorola 68060, ATI Radeon 9000 RV250 | ![EmuTOS z PCI](docs/zrzuty/12_emutos_pci_aramis.png)<br>EmuTOS z obsługą PCI na Aramis 060 (start → ATOSBOOT → ATOS) |
| ![Task Manager z priorytetami (HIGH/NORM/LOW)](docs/zrzuty/13_taskmgr_priorytety.png)<br>Task Manager z priorytetami (HIGH/NORM/LOW) – test PRIOTEST na 68060 | ![Task Manager](docs/zrzuty/14_taskmgr_32_procesy.png)<br>Task Manager: 29 procesów (12 wierszy + „+17 MORE”), 32 miejsca |
| ![Dwa programy TOS naraz](docs/zrzuty/15_dwa_programy_tos.png)<br>Dwa programy TOS naraz: świat EmuTOS i persona TOS, każdy w swoim oknie (68030) | |

Zrzuty pochodzą z emulatora Hatari z modelem naszego sprzętu (test `tools/release_test.py`).

Rendery płytek Aramis 060 (Blender z plików KiCad; szczegóły w repozytorium
[Aramis060](https://github.com/vonnegut38/Aramis060)):

| | |
|---|---|
| ![Aramis 060 – widok ogólny](docs/zrzuty/aramis_1_overview.jpg) | ![68060 na płytce](docs/zrzuty/aramis_2_68060.jpg) |
| ![Taśmy połączeniowe](docs/zrzuty/aramis_3_tasmy.jpg) | ![Płytka CPU z góry](docs/zrzuty/aramis_4_cpu_gora.jpg) |
| ![Płytka 3× PCI](docs/zrzuty/aramis_5_pci.jpg) | |

---

## Na czym to działa

| Konfiguracja | Procesor | Pamięć | Grafika | Dysk | Stan |
|---|---|---|---|---|---|
| Mega ST + **TF536** | 68030 50 MHz (bez FPU) | 4 MB ST + 64 MB ALT-RAM | ET4000 przez adapter **VOFA** (MegaBus), 800×600×256 | IDE / **CF** | działa (Hatari, wcześniejsze testy na sprzęcie) |
| Mega ST + **PAK68/3 + FRAK/1** | 68030 | 4 MB ST + 16 MB TT-RAM | ET4000 / VOFA | **ACSI** (np. ACSI2STM, karta SD) | działa w Hatari |
| Mega ST + PAK68/3 **bez FRAK** | 68030 | tylko 4 MB ST | Shifter mono 640×400 | ACSI | działa, pulpit mono, bez trybu ST |
| Mega ST + **Aramis 060** + płytka 3× PCI | 68060 50 MHz | 4 MB ST + 64 MB SDRAM | **PCI**: Radeon 7000/9000/9200, GeForce3 | IDE / CF | **tylko emulator** (płytka przed produkcją) |
| Mega ST + Aramis 040 | 68040 / 68LC040 | jak wyżej | PCI / ET4000 | IDE / CF | emulator; projekt 040 zastąpiony przez 060 |
| Mega ST **bez akceleratora (68000)** | 68000 8 MHz | 4 MB ST | Shifter mono | ACSI | **zamknięte** – ostatnia wersja: `KERNEL0.SYS` (patrz niżej) |

Uwagi:
- Jądro jest kompilowane dla **68020 i nowszych** (`-m68020-60 -msoft-float`): działa na 030, 040,
  060, także bez FPU (TF536 nie ma FPU, 68LC040/LC060 też nie).
- **68000:** obsługa zamknięta 04.12.2026. BIOS na 68000/68010 sam ładuje zamrożone jądro
  `\SYSTEM\KERNEL0.SYS` (jest w obrazie wydania); nowe funkcje są już tylko dla 030+.
- Pełnoekranowy **tryb ST** (gry ST/STE) wymaga **68030** (używa PMMU 030). Na 040/060
  programy TOS uruchamiają się w oknie.
- Monitor: VGA na karcie ET4000/PCI. Gdy karta nie daje obrazu, przytrzymaj **Alt** przy
  włączaniu – obraz wraca na monitor Shiftera.

---

## Jak to działa

```
 włączenie / reset
        │
        ▼
 ┌──────────────┐  albo: TOS/EmuTOS w ROM → C:\AUTO\ATOSBOOT.PRG → ATOSBIOS.IMG do TT-RAM → reset
 │  BIOS ATOS   │  albo: loader Flasha Aramis → menu 1 ATOS BIOS / 2 EmuTOS / 3 TOS / R Recovery
 │  (ROM/Flash) │
 └──────┬───────┘  POST: CPU, pamięć, grafika (ET4000 / PCI PnP), zegar, klawiatura, dysk, ISA PnP
        ▼
   \SYSTEM\BOOT.SYS ──► \SYSTEM\KERNEL.SYS  (68000: KERNEL0.SYS, awaryjnie: KERNEL.BAK)
        ▼
   jądro: procesy i wiadomości, pamięć ST/TT, FAT12/16/32 z tablicą AHDI albo MBR (zapis odporny na reset), sterowniki
   (\SYSTEM\DRV: ET4000, RADEON7K/9K, GF3, dźwięk, USB z pendrive'em, sieć NET.SYS, dysk N: przez SMB.SYS), kompozytor okien
        ▼
   usługi INIT / GFX / GUI ──► DESKTOP.APP (pulpit, okna plików, dock) + aplikacje .APP
        ▼
   „świat TOS”: EmuTOS w RAM (WORLD.IMG / STTOS.IMG) – programy TOS/GEM w oknie
   albo na pełnym ekranie w trybie ST (tylko 68030)
```

Najważniejsze cechy:
- **Kompozytor okien** w jądrze: każde okno ma własny bufor, odświeżane są tylko zmienione
  obszary, wysyłka na kartę porównuje z kopią ekranu i zapisuje tylko zmienione słowa
  (szybkie pętle `movem.l` / `cmpm.l`).
- **Pulpit**: kilka okien plików naraz, przeciąganie (lewy przycisk = kopiuj, Alt = przenieś,
  prawy = menu „Copy here / Move here”), dock, motywy, czcionka UI 8×16 z małymi literami.
- **Jądro A/B**: po 30 s pracy pulpitu jądro zapisuje się jako `\SYSTEM\KERNEL.BAK`. Gdy
  `KERNEL.SYS` jest uszkodzony, BIOS sam bierze kopię; klawisz **B** w menu BIOS-u też.
- **Zapis plików odporny na reset**: nowa treść trafia do wolnych klastrów, wpis katalogu
  przełącza się jednym zapisem sektora – po zaniku zasilania plik jest kompletny (stary albo nowy).
- **PCI (Aramis)**: BIOS wykrywa mostek PLX 9054, robi PCI Plug and Play i przekazuje wynik
  jądru; jądro ładuje sterownik karty z `\SYSTEM\DRV` (Radeon R100–RV280, GeForce3/4 Ti).
- **Pomiary wbudowane**: jądro prowadzi statystyki (`atos_stats`) i opis ekranu (`atos_ui`),
  z których korzystają testy automatyczne (`tools/atosctl.py`, `tools/atos_perf.py`).

---

## Wielozadaniowość

### Jak działa dziś
ATOS ma **wywłaszczającą wielozadaniowość** programów natywnych (`.APP`) na jednym procesorze.
Kod jest w `ATOS 2.1/system/kernel_exception.c` (procesy, planista, wywołania systemowe) i
`kernel_entry.S` (przerwania, przełączanie kontekstu).

- **Zegar:** przerwanie Timer C z układu MFP (wektor `$45`) to jedyne źródło przerwań MFP, jakie
  włącza jądro. Każdy jego takt (50 na sekundę) może przerwać program użytkownika
  (`kernel_user_preempt_context`). Jądro zapisuje wtedy rejestry D0–D7/A0–A6, USP, PC i SR
  procesu, a planista wybiera następny.
- **Procesy:** tabela ma **32 miejsca**, gdy jest co najmniej 4 MB TT/ALT-RAM (sama tabela też
  leży w TT-RAM), a **12** na ST bez TT-RAM (`kernel_user_tables_init`); 4 z nich zajmują od
  startu INIT, GFX, GUI i pulpit. Programy działają w **trybie użytkownika** procesora i proszą jądro o
  usługi przez `trap #0` (zamrożone ABI 1.0, `include/app_abi.h`, `docs/APP-ABI.md`). Stany
  procesu: READY, RUNNING, SLEEPING (`sleep`), WAITING (czeka na zakończenie potomka),
  INPUT (czeka na klawiaturę lub mysz), MESSAGE (czeka na wiadomość), SUSPENDED (wstrzymany
  w menedżerze procesów), TERMINATED.
- **Planista:** algorytm round robin z **kwantami czasu** zależnymi od **priorytetu** (od ABI 1.6,
  wywołanie 97 `ATOS_CALL_PRIORITY`, w Task Managerze przycisk PRIO / F7):

  | Priorytet | sesja na ekranie | sesja w tle |
  |---|---|---|
  | HIGH | 32 takty | 4 takty |
  | NORMAL (domyślny) | 16 taktów | 1 takt (z jednym procesem w tle ok. 6% CPU) |
  | LOW | 4 takty | 1 takt |

  Proces LOW jest dodatkowo pomijany co drugą kolejkę, gdy czeka proces NORMAL/HIGH, ale nie
  jest głodzony.
  `sleep(0)` oddaje procesor dobrowolnie. Po każdym takcie sterowanie przechodzi raz przez
  pętlę jądra, która obsługuje klawiaturę i mysz, budzi śpiące procesy i składa klatkę obrazu,
  więc dwa programy liczące bez przerwy nie zagłodzą interfejsu.
- **Komunikacja:** każdy proces ma skrzynkę na 16 wiadomości po 4 słowa 32-bitowe (zdarzenia
  klawiatury i myszy mogą zająć najwyżej 4, reszta zostaje na odpowiedzi usług). Pod nazwą
  można zarejestrować **usługę** (do 16: INIT, GFX, GUI...), a klienci wysyłają do niej
  żądania. Pulpit i aplikacje rysują przez usługę GUI do własnych okien kompozytora.
  `spawn`/`wait` uruchamiają procesy potomne i czekają na nie.
- **Sesje:** 3 niezależne sesje (konsole lub pulpity), każda z własnym właścicielem
  klawiatury i fokusem; przełączanie klawiszami **Shift+Alt+F10** albo z menu. Sesje działają
  na Shifterze, ET4000/VOFA i kartach PCI (Radeon/GeForce). Nowa sesja z listy „Desk” na pasku
  („Add Desk”) dostaje własny pulpit.
- **Ochrona i limity:** każdy proces ma własną przestrzeń adresową MMU (punkt 1 niżej), limit pamięci (1 MB ST-RAM i do 16 MB TT-RAM),
  strażników stosu i sterty sprawdzanych przy każdym przełączeniu, opcjonalny watchdog
  czasu oraz własne uchwyty plików. Błąd procesu (bus error, address error, dzielenie przez
  zero...) kończy tylko ten proces; menedżer procesów pokazuje go jako ZOMBIE.
- **Świat TOS** (EmuTOS w oknie) **nie jest** procesem `.APP`: działa jako osobny wycinek czasu
  pętli jądra, do następnego taktu Timer C. Gdy okno TOS nie ma fokusu i program czeka na
  zdarzenia, dostaje co 8. wycinek; gdy ma fokus, dostaje dodatkowe.

### Co trzeba dokończyć
1. ~~**Izolacja pamięci (MMU)**~~ – **zrobione 29.12.2026 (1a):** każdy program `.APP` ma własne
   drzewo stron 4 KB (`system/kernel_mmu.c`), w którym są tylko jego obraz, stos i bloki ALLOC.
   Zapis lub odczyt cudzej pamięci (innego procesu albo jądra) daje błąd magistrali i kończy
   tylko ten program (-258). Jądro, przerwania, okno TOS i persona TOS dalej widzą całą pamięć:
   na 68030 przez rejestr TT0 dla kodów funkcji nadzorcy, na 68040/060 przez DTT0/ITT0 tylko
   dla trybu nadzorcy. Tłumaczenie jest włączone tylko wtedy, gdy działa program ATOS, a jądro
   ustawia rejestry TT przy każdym przełączeniu, bo EmuTOS w oknie zmienia je przy starcie.
   Obrazy programów, stosy i bloki ALLOC są wyrównane do 4 KB, więc nie dzielą strony z
   danymi jądra. MMU włącza się dopiero po próbie (odczyt `MOVES` przez stronę przestawioną
   na inną): procesor bez MMU albo Hatari z `--mmu off` działa jak dawniej. Test
   `ATOS-MMU-TEST.command` (`tools/mmu_test.py`, `PRIOTEST MMU`): na 030 + ET4000 i 060 +
   Radeon (Hatari `--mmu on`) proces potomny próbujący zapisać i odczytać blok rodzica ginie,
   znacznik rodzica zostaje, system działa dalej.
   **Zostaje (1b):** strony kodu tylko do odczytu, ochrona obszarów programów uruchamianych
   starą ścieżką RUN (obraz niewyrównany), dobór trybu pamięci podręcznej 040/060 na prawdziwej
   karcie Aramis.
2. **Kilka programów TOS naraz** – **częściowo zrobione 29.12.2026 (2a):** świat TOS (EmuTOS
   w oknie) uruchamia jeden program naraz. Gdy jest zajęty, drugi program TOS idzie teraz do
   **persony TOS** (`tos_prg.c`) i działa we własnym oknie obok – dwa programy TOS naraz
   (dotąd drugi dostawał odmowę). Persona działa na 68000–68030; na 040/060 drugi program
   nadal czeka. Przy okazji naprawione w personie: ścieżki względne liczone od bieżącego
   katalogu (start = folder programu), Fcreate/Fdelete/Dcreate/Ddelete/Frename (zawsze
   zgłaszały błąd) i zapis powiększający plik. Test `ATOS-TOS-MULTI-TEST.command`
   (`tools/tos_multi_test.py`, program `TOSCOUNT.TOS` w `\TOS\COUNT1` i `\TOS\COUNT2`):
   na 030 dwa okna liczą równocześnie przez 20 s i oba zapisują wynik.
   **Zostaje (2b, plan G1.3–G1.5):** więcej niż dwa programy – kilka instancji persony
   (dziś ok. 200 zmiennych globalnych w `tos_prg.c`, `tos_vdi.c`, `tos_gdos.c`, `tos_audio.c`
   opisuje jeden program), każda z własnym oknem, klawiaturą i stroną 0; persona na 040/060.
3. **Jądro bez wywłaszczania** – **częściowo zrobione 29.12.2026 (3a):** duży odczyt pliku
   (wywołanie READ powyżej 16 KB) nie blokuje już systemu. Proces przechodzi w stan `IO`
   (widoczny w Task Managerze), a jądro czyta za niego porcjami po 16 KB między przydziałami
   czasu innych procesów; po ostatniej porcji proces wraca z wynikiem. Test
   `ATOS-IO-TEST.command` (`tools/io_test.py`, `PRIOTEST IO`/`IOB`) czyta 1 MB, a drugi proces
   mierzy najdłuższą przerwę w swoim działaniu: na 060 + Radeon spada ona z 574 ms do 53 ms,
   na 030 + ET4000 z 5,9 s do 0,6 s. Cena: sam odczyt trwa ok. 1,6 raza dłużej.
   **Zostaje (3b):** zapis (SAVE), kopiowanie i operacje katalogowe są nadal synchroniczne;
   sterowniki IDE/ACSI dalej pracują w trybie PIO bez przerwań i kolejki.
4. ~~**Limity tablic**~~ – **zrobione 29.12.2026:** tablica procesów jest przydzielana przy starcie
   w TT/ALT-RAM (32 miejsca, bez TT-RAM 12), usług jest 16, skrzynka mieści 16 wiadomości; Task
   Manager pokazuje procesy ze wszystkich miejsc. Test `ATOS-TABLES-TEST.command`
   (`tools/tables_test.py`, `PRIOTEST MANY`): na 060 + Radeon i 030 + ET4000 uruchamia
   24 dodatkowe procesy, 12 nowych usług i 15 wiadomości naraz; Task Manager pokazuje wtedy
   12 wierszy i „+17 MORE”. Przy okazji naprawiony błąd: przy pełnej liście Task Manager wysyłał
   ponad 80 elementów rysowania w jednej paczce, jądro ją odrzucało i okno się nie pojawiało.
5. ~~**Sesje na kartach PCI**~~ – **sprawdzone 29.12.2026:** działały już wcześniej (warunek w
   `kernel_main.c` obejmuje każdą kartę, także Radeon). Test `ATOS-SESSIONS-TEST.command`
   (`tools/sessions_pci_test.py`) na 060 + Radeon 9000 i 030 + ET4000 tworzy sesję 2
   („Add Desk”) i przełącza Shift+Alt+F10 tam i z powrotem.
6. ~~**Priorytety**~~ – **zrobione 29.12.2026:** HIGH / NORMAL / LOW (tabela wyżej), ABI 1.6,
   kolumna i przycisk PRIO w Task Managerze. Test `ATOS-PRIO-TEST.command` (`tools/prio_test.py`,
   program `PRIOTEST.APP`): trzy procesy liczące przez 5 s; na 060 + Radeon policzyły
   HIGH 12 806, NORMAL 8 365, LOW 1 471, na 030 + ET4000 1 732 / 1 052 / 187.
7. **Testy na sprzęcie** – **przygotowane 29.12.2026:** program `STRESS.APP` (w `\SYSTEM\APP`
   obrazu, źródło `system/stress.c`) do uruchomienia na prawdziwym Atari. Z terminala:
   `STRESS` (5 minut), `STRESS 30` (30 minut) albo `STRESS T90` (90 sekund); można też go
   uruchomić dwuklikiem. Każda runda:
   - 6 procesów roboczych z losowymi priorytetami przydziela bloki pamięci w ST-RAM i TT-RAM,
     wypełnia je wzorem, ciągle go sprawdza, zwalnia bloki i przydziela nowe, a co pół sekundy
     wysyła wiadomość do procesu głównego;
   - proces plikowy czyta `\SYSTEM\KERNEL.SYS` jednym wywołaniem READ (suma kontrolna musi być
     w każdej rundzie ta sama), zapisuje 32 KB do `C:\STRESS.DAT`, odczytuje je, porównuje i
     kasuje;
   - jeden proces próbuje zapisać pamięć procesu głównego (z MMU ginie).

   Proces główny zbiera kody wyjścia wszystkich procesów, liczy błędy i na koniec porównuje
   wolną pamięć jądra z początkową. Postęp jest na konsoli, a raport w `C:\STRESS.TXT`,
   zapisywanym po każdej rundzie, więc po zawieszeniu też zostaje. W Hatari
   (`ATOS-STRESS-TEST.command`, `tools/stress_test.py`, 90 s):

   | maszyna | rundy | procesy | sprawdzona pamięć | MMU | wynik |
   |---|---|---|---|---|---|
   | 030 + ET4000 | 6 | 48 | 25 MB | intruz zabity 6/6 | PASS |
   | 060 + Radeon (`--mmu off`) | 8 | 64 | 470 MB | brak ochrony (bez MMU) | PASS |

   Ubytek ok. 67 KB TT-RAM na 030 to drzewa stron MMU, które jądro zostawia w miejscach tabeli
   procesów do ponownego użycia. **Zostaje:** uruchomić `STRESS 30` na TF536 i na karcie
   Aramis 060 i wpisać tu wyniki.

---

## Postęp prac

**Gotowe (działa w Hatari, testy automatyczne):**
- BIOS z POST, menu, kontrolą dysku po nieczystym zamknięciu, ISA PnP i PCI PnP
- start z ROM, z `\AUTO` pod TOS/EmuTOS (68030/040/060), z Flasha Aramis
- jądro 020+, kopia `KERNEL.BAK` i powrót do niej, `KERNEL0.SYS` dla 68000
- pulpit 256 kolorów, wiele okien, drag & drop, nowy wygląd, szybkie przełączanie okien
- świat TOS w oknie (EmuTOS), tryb ST dla gier (68030), pliki `TOS.CFG` / `.SLV`
- sterowniki PCI: Radeon 7000/9000/9200, GeForce3; ARABENCH (test wydajności)
- menedżer dysków DISKS (AHDI i MBR, formatowanie FAT16/FAT32), długie nazwy plików (VFAT) w jądrze
- przeglądarka WebATOS: karty, HTML, CSS, tabele, obrazki; HTTPS przez proxy, a wprost z Atari na 68060
- aplikacje: Commander, Terminal, Sysinfo, Task Manager, Settings, Note, Modplay, Unpack/Unrar, Arkanoid
- NetUSBee: pendrive (FAT32/MBR) i sieć – DHCP, DNS, TCP, dysk **N:** z udziału SMB2 (Windows),
  udostępnianie katalogu Atari dla Windows (serwer SMB2), okno ustawień NETWORK

**W toku / do zrobienia:**
- WebATOS: HTTPS wprost z Atari na 68030 (do sprawdzenia na TF536), formularze, cache
- test sieci, pendrive'a i przeglądarki na prawdziwym sprzęcie
- pierwsze uruchomienie na prawdziwej karcie **Aramis 060** (płytki przed zamówieniem)
- MMU 68040/68060 i ramki wyjątków formatu 7 (dziś start bez MMU)
- tryb ST (pełny ekran) na 040/060 – dziś tylko 030
- ekran awaryjny (PANIC) czytelny na karcie 8 bpp
- AES/VDI w oknie są niepełne – część programów GEM działa lepiej w trybie ST
- pozostałe punkty wielozadaniowości z rozdziału [Co trzeba dokończyć](#co-trzeba-dokończyć)

Szczegóły: `ATOS 2.1/CEL-SPRZETOWY.md` (wymagania 030/040/PCI), `ATOS 2.1/docs/BETA5-ZMIANY.TXT`.

---

## Kompilacja

Wymagania:
- **m68k-elf-gcc** (binutils + gcc dla `m68k-elf`, z multilib 68000 i 68020), np. z Homebrew
  albo zbudowany ze źródeł;
- **GNU make 4.x** (`gmake` na macOS – systemowe `make` 3.81 nie wystarczy);
- **python3** (+ Pillow do ikon), do narzędzi obrazu wystarczy sam Python.

```bash
cd "ATOS 2.1"
gmake TOS=1 -j8          # BIOS, jądro, aplikacje, sterowniki PCI, ATOSBOOT.PRG + ATOSBIOS.IMG
gmake check              # testy hosta (FAT, kompozytor, grafika, wideo...)
```

Najważniejsze wyniki w `ATOS 2.1/build/`:

| Plik | Co to jest |
|---|---|
| `bios_mste.bin` | BIOS ATOS 256 KB pod `$E00000` (EPROM TF536 / slot 1 Flasha Aramis) |
| `bios_mste_hi.bin`, `_lo.bin` | ten sam BIOS rozdzielony na dwa układy |
| `atos-bios-tf536-st-dual.bin` | podwójny ROM: BIOS ST + BIOS TF536 (2 banki) |
| `system/KERNEL.SYS` | jądro (68020+) |
| `system/ATOSBOOT.PRG`, `ATOSBIOS.IMG` | start ATOS spod TOS/EmuTOS (`C:\AUTO`) |
| `system/*.APP`, `*.SYS` | aplikacje, usługi, sterowniki (`RADEON7K.SYS`, `RADEON9K.SYS`, `GF3.SYS`...) |

EmuTOS używany w świecie TOS (`WORLD.IMG`, `STTOS.IMG`) budujesz ze źródeł EmuTOS z łatkami z
`ATOS 2.1/port/` (wersja upstream w `port/UPSTREAM`, skrypt `tools/vendor_emutos.sh`;
budowanie: `tools/build_world.py` i `tools/build_sttos.py`).

---

## Obraz dysku i karta CF/SD

### Gotowy obraz
W [Releases](https://github.com/vonnegut38/ATOS_SYSTEM_303/releases) jest
`ATOS21_beta3_IDE_ACSI.img.zip` – obraz 768 MB (C: 256 MB, D: 512 MB, partycje AHDI/FAT16).
**Ten sam obraz pasuje do IDE/CF (TF536, Aramis) i ACSI (PAK68/3, ACSI2STM).** Zawiera tylko
ATOS, nasze programy i EmuTOS (GPL) – bez TOS Atari i bez gier komercyjnych.

W Releases jest na razie **beta3** (bez sieci, DISKS i przeglądarki). Obraz beta5 trzeba zbudować
samemu; instrukcja dla testera: [BETA5-CZYTAJ.TXT](ATOS%202.1/docs/BETA5-CZYTAJ.TXT).

### Własny obraz
```bash
cd "ATOS 2.1"
gmake TOS=1 -j8
python3 tools/mk_release_image.py --source <obraz-z-poprzedniej-wersji.img> \
        --build build --out ATOS21.img --version 2.1-beta5 \
        --changes docs/BETA5-ZMIANY.TXT --readme docs/BETA5-CZYTAJ.TXT
python3 tools/fat_fsck.py ATOS21.img          # musi być: 0 błędów
```
`--source` to obraz poprzedniej wersji (np. beta3 z Releases): narzędzie bierze z niego
**tylko** pliki z białej listy (system, nasze aplikacje, ikony), resztę podmienia świeżymi plikami
z `build/`, tworzy nowe partycje i sprawdza wynik. Do wgrania całego katalogu na istniejący obraz
służy `tools/install_tree.py <obraz.img> <katalog-w-obrazie> <katalog-na-dysku>`; po każdej zmianie
warto sprawdzić obraz przez `tools/fat_fsck.py`.

### Nagranie na kartę
Obraz nagrywa się **1:1 na całą kartę** (nie na partycję):
- macOS: `diskutil list` → `diskutil unmountDisk /dev/diskN` → `sudo dd if=ATOS21_beta3_IDE_ACSI.img of=/dev/rdiskN bs=4m`
- Linux: `sudo dd if=ATOS21_beta3_IDE_ACSI.img of=/dev/sdX bs=4M conv=fsync`
- Windows/macOS/Linux: **balenaEtcher**

Karta musi mieć **co najmniej 1 GB**. Dla **TF536 i Aramis** – karta **CF w trybie IDE**
(adapter CF→IDE 40/44 pin); dla **ACSI2STM** – karta SD **do 1 GB** (ACSI z komendami 6-bajtowymi).
Po nagraniu sprawdź na komputerze: `python3 tools/fat_fsck.py /dev/rdiskN` (opcjonalnie).

---

## Pliki z peceta: pendrive i karty FAT32

Od 29.12.2026 ATOS czyta i zapisuje nośniki przygotowane na pececie:
- **tablica partycji MBR** (partycje podstawowe i rozszerzone) obok tablicy Atari (AHDI),
  a także nośnik bez tablicy partycji; tablica AHDI ma pierwszeństwo;
- **FAT32** (obok FAT12/FAT16), także zapis; katalog główny jako łańcuch klastrów,
  28-bitowe wpisy FAT, licznik wolnych klastrów z sektora FSInfo;
- **pendrive przez NetUSBee** (`\SYSTEM\DRV\USB.SYS`, układ ISP1160 w porcie ROM):
  pamięć masowa USB klasy Bulk-Only z poleceniami SCSI. Po podłączeniu jego partycje
  dostają kolejne litery dysków (za C:, D:...), po wyjęciu znikają, a po ponownym
  podłączeniu wracają pod tą samą literą.

Jak przenieść pliki z peceta:
1. Sformatuj pendrive albo kartę jako **FAT32 z tablicą MBR**. Nośniki większe niż 32 GB
   przychodzą zwykle jako exFAT, a ATOS go nie czyta: trzeba je przeformatować na FAT32
   (Windows robi to w oknie tylko do 32 GB; większe np. narzędziem `fat32format` albo
   `mkfs.vfat` w Linuksie).
2. Skopiuj pliki i podłącz pendrive do NetUSBee (albo włóż kartę do czytnika CF/SD na IDE).
3. W ATOS pliki są widoczne pod następną literą dysku, np. `E:`.

**Długie nazwy (VFAT, od 30.12.2026)** – warstwa FAT jądra czyta i zapisuje długie nazwy jak
Windows: plik można otworzyć pod długą nazwą albo jej skrótem 8.3, w każdym miejscu ścieżki;
nowy plik, katalog, zmiana nazwy i przeniesienie zapisują wpisy długiej nazwy i skrót
`NAZWA~1.EXT`, a kasowanie i przeniesienie je sprzątają – w tej samej transakcji co wpis 8.3
(odporność na reset zostaje). Pełny katalog rośnie o klaster. Znaki: ASCII i litery łacińskie
zestawu Atari (ä, é, ö, ü…) w obie strony, polskie litery w odczycie jako litery bez ogonków.
Dziś długie nazwy widać przez sieć (serwer SMB); okna plików, Commander i programy TOS
pokazują jeszcze nazwy 8.3 (kolejny krok: nowe wywołania ABI dla aplikacji).

Ograniczenia: exFAT i NTFS nie są obsługiwane;
transfer przez NetUSBee jest odpytywany (bez przerwań), więc wolniejszy niż IDE.

Testy: `ATOS-FAT32-TEST.command` (`tools/fat32_test.py`) tworzy obraz MBR + FAT32 z plikami
także w klastrach powyżej 65535 i podpina go jako drugi dysk IDE na 030 i 060; jądro czyta
pliki, zapisuje nowy plik i katalog, kasuje plik, a obraz po teście sprawdza własny czytnik
FAT32 i `fsck.fat` – PASS. `ATOS-USB-DISK-TEST.command` (`tools/usb_disk_test.py`) robi to
samo przez pendrive na NetUSBee w Hatari (emulator dostał urządzenie pamięci masowej:
`--netusbee on --usb-disk <obraz>`) – PASS. Na prawdziwym NetUSBee nie było jeszcze testu.

## Menedżer dysków (DISKS)

Od 30.12.2026 ATOS ma graficzny menedżer dysków w stylu „Zarządzania dyskami” Windows
i HDToolBoxa z Amigi: ikona **Disks** na pulpicie (`\SYSTEM\APP\DISKS.APP`).
- Po lewej lista dysków: IDE master/slave, ACSI 0–7, pendrive na NetUSBee, stacja A:.
  Pojemność podaje ROM (dysk rozruchowy) i USB; inne dyski są mierzone odczytem
  (dopisek „PROBED”).
- Po prawej wybrany dysk: rodzaj tablicy, pasek z partycjami (kliknięcie wybiera)
  i lista: litera dysku, rozmiar, system plików, etykieta.
- Przyciski (i klawisze F1–F7): **NEW AHDI** – nowa tablica Atari (TOS/EmuTOS, FAT16,
  do 4 partycji po maks. 512 MB), **NEW MBR** – tablica pecetowa (pendrive, karta dla
  peceta: FAT32 od 512 MB, mniejsze FAT16), **ADD** – partycja o rozmiarze z pola
  SIZE MB (puste = całe wolne miejsce), **DELETE**, **FORMAT** – formatowanie wybranej
  partycji (albo dyskietki 720 KB w A:), **WRITE** – zapis tablicy i formatowanie nowych
  partycji, **UNDO**. Etykieta z pola LABEL.
- Zmiany są najpierw tylko w oknie; każdy zapis trzeba potwierdzić wpisaniem `YES`.
- **Dysk rozruchowy jest tylko do odczytu.** Przed zapisem woluminy dysku są odłączane,
  a po nim system czyta tablicę ponownie: nowe partycje dostają litery bez restartu –
  te same, które dysk miał wcześniej (D: zostaje D:).

Jądro: nowe wywołanie `ATOS_CALL_DISK` (99, `include/atos_disk.h`) – lista dysków,
odczyt i zapis sektorów (bufor w ST-RAM, odmowa dla dysku rozruchowego i dysku
z podłączonymi woluminami), odłączenie i ponowny odczyt tablicy. Tablice i formatowanie:
`system/diskcore.c` (ten sam kod sprawdzany na pececie: `tests/test_diskcore_host.c`
+ `fsck.fat`). Test w Hatari: `ATOS-DISKS-TEST.command` (`tools/disks_test.py`) – pusty
dysk 1 GB jako IDE slave, AHDI 300 + 512 MB, potem MBR FAT32, `fsck.fat` obrazu.

## Sieć: NetUSBee i dysk N: (SMB)

Od 29.12.2026 ATOS ma sieć przez **NetUSBee** (połowa Ethernet: układ RTL8019AS w porcie ROM).
- `\SYSTEM\DRV\NET.SYS` – sterownik RTL8019 (odpytywany, port ROM nie ma przerwań) i stos
  IPv4: ARP, ICMP (ping), UDP, klient **DHCP**, resolver **DNS**, mały **TCP** (połączenia
  wychodzące, retransmisje). Ładuje się sam, gdy jądro znajdzie NetUSBee.
- `\SYSTEM\DRV\SMB.SYS` – klient **SMB2** (dialekty 2.0.2 i 2.1): logowanie NTLMv2 w SPNEGO,
  każde zapytanie podpisane HMAC-SHA256, podpisy odpowiedzi serwera sprawdzane. Udział
  z Windows (albo Samby, macOS, NAS-a) jest w ATOS **dyskiem N:** – działa wszędzie tam,
  gdzie inne dyski: okno plików, Commander, programy TOS (otwórz, czytaj, zapisz, nowy
  katalog, zmień nazwę/przenieś, usuń). Długie nazwy widać jako 8.3 (krótka nazwa z serwera
  albo `NAZWA~1.EXT` nadana przez ATOS).

**Okno NETWORK** (`\SYSTEM\APP\NETWORK.APP`, ikona *Network* na pulpicie) – jak „Protokół
TCP/IPv4” w Windows:
- strona **TCP/IP**: bieżący stan (adres, maska, brama, DNS, MAC, odebrane ramki, stan DHCP),
  wybór **DHCP** albo **stały adres** (IP, maska podsieci, brama), serwer **DNS** (przy DHCP
  puste = z serwera DHCP) i **nazwa komputera** (wysyłana do serwera DHCP);
- strona **SHARE N:**: serwer, udział, użytkownik, hasło (gwiazdki), domena, port;
- **APPLY** sprawdza wpisy (zły adres, maska, brama spoza podsieci), zapisuje
  `\SYSTEM\NET.CFG` i `\SYSTEM\SMB.CFG` i od razu je stosuje – **bez restartu**.
Klawisze: TAB / strzałki – następne pole, F1 / F2 – strona, ENTER – APPLY, ESC – zamknij.

`\SYSTEM\NET.CFG` (brak pliku = DHCP):
```
DHCP=0
IP=192.168.1.50
MASK=255.255.255.0
GW=192.168.1.1
DNS=192.168.1.1
HOSTNAME=MEGAST
```

Konfiguracja udziału – plik `\SYSTEM\SMB.CFG` (bez niego SMB.SYS się nie ładuje i nie ma dysku N:):
```
SERVER=192.168.1.10
SHARE=atari
USER=jan
PASSWORD=haslo
DOMAIN=
PORT=445
```
`SERVER` to adres IP albo nazwa (przez DNS z DHCP). `DOMAIN` puste = domena podana przez
serwer (konto lokalne). Po stronie Windows: udostępnij folder, daj użytkownikowi prawo
zapisu. Hasło leży w pliku jawnym tekstem – użyj osobnego konta tylko do tego udziału.

Ograniczenia: brak szyfrowania SMB 3 (udział z wymuszonym szyfrowaniem nie zadziała), brak
SMB1, tylko 8.3, operacje są blokujące (jądro czeka na serwer jak na dysk), prędkość
ogranicza odpytywany port ROM. FTP i serwer plików (ATOS jako udział) – jeszcze nie.

Testy: `ATOS-NET-ALL.command` buduje Hatari Aramis z emulacją RTL8019 (libslirp: sieć
10.0.2.x, Mac = 10.0.2.2) i uruchamia `tools/net_test.py` (DHCP, ping, DNS, TCP echo 20000 B –
PASS), `tools/netcfg_test.py` (stały adres z NET.CFG, ruch na nim, okno NETWORK, przełączenie
na DHCP bez restartu – PASS) oraz `tools/smb_test.py` (serwer SMB impacket na Macu: zapis, stat, odczyt, lista
z długą nazwą, 100000 B, zapis w środku pliku, mkdir, przeniesienie, kasowanie – PASS).
`tests/test_smb_client.py` sprawdza SMB.SYS na hoście (Linux + impacket), w tym wykrycie
złego podpisu. Na prawdziwym NetUSBee i z prawdziwym Windows nie było jeszcze testu.

### Udostępnianie: katalog Atari jako dysk w Windows

ATOS może też działać jako **serwer plików** dla Windows: wybrany katalog dysku C: widać
w Windows jako dysk sieciowy („Mapuj dysk sieciowy”, np. `\\MEGAST\ATARI` albo
`\\192.168.1.50\ATARI`).
- `\SYSTEM\DRV\SMBD.SYS` – serwer **SMB2** (2.0.2 / 2.1 – mówią nim Windows 7, 10 i 11):
  logowanie **NTLMv2** z hasłem sprawdzanym na Atari (bez dostępu dla gościa), wymiana klucza
  sesji, podpisy HMAC-SHA256 odpowiedzi i sprawdzanie podpisów zapytań; do 2 klientów naraz.
- NET.SYS przyjmuje połączenia przychodzące (port 445) i odpowiada na zapytania NetBIOS
  o nazwę komputera (`HOSTNAME`), więc Windows znajduje Atari pod nazwą, nie tylko po IP.
- W oknie NETWORK, strona **SHARING**: `[X] SHARE FOLDER`, nazwa udziału, katalog (na C:),
  użytkownik, hasło, `[X] READ ONLY`. APPLY uruchamia serwer od razu. Plik:
  `\SYSTEM\SMBD.CFG` (`ENABLE=1`, `NAME=ATARI`, `PATH=C:\`, `READONLY=0`, `USER=`, `PASSWORD=`).

W Windows: Eksplorator → Ten komputer → Mapuj dysk sieciowy → `\\MEGAST\ATARI`, zaznacz
„Połącz, używając innych poświadczeń” i podaj użytkownika i hasło z okna SHARING.

Długie nazwy działają (VFAT w jądrze): Windows widzi i tworzy pliki o długich nazwach.
Ograniczenia: tylko dysk C:; plik zapisywany z Windows jest trzymany
w pamięci i zapisywany na dysk Atari przy zamknięciu (do 32 MB na plik); brak
powiadomień o zmianach (Eksplorator odświeża się klawiszem F5); prędkość ogranicza
NetUSBee (dziesiątki KB/s).

Testy: `ATOS-SMBD-TEST.command` (`tools/smbd_test.py`) – w Hatari slirp przekierowuje port
44500 Maca na 445 Atari, klient impacket (SMB2 + NTLMv2 + SPNEGO, jak Windows) loguje się,
czyta, zapisuje, tworzy katalog, przenosi, kasuje, używa długich nazw; złe hasło jest odrzucane;
po teście fsck obrazu. Serwer jest też testowany na hoście (`tests/smbd_host.c`) klientami
impacket i smbprotocol – ten drugi wymaga podpisów i używa zapytań złożonych (compound).

## Przeglądarka WWW (WebATOS)

Od 31.12.2026 (etap A) ATOS ma własną przeglądarkę: ikona **WWW** na pulpicie
(`\SYSTEM\APP\WEB.APP`). Własny, mały silnik pisany pod Atari (bez JavaScriptu, Flasha, Javy).
- **Karty jak w Operze**: Ctrl+T nowa, Ctrl+W zamknij, Ctrl+Tab następna, klik na „+”;
  prawy przycisk na linku otwiera go w nowej karcie; pomarańczowa kropka = karta się ładuje.
- Pasek: wstecz, dalej, odśwież/zatrzymaj, strona startowa, adres (Ctrl+L / F6). Słowa bez
  kropki w pasku adresu = wyszukiwanie w FrogFind.
- **CSS (etap B, 31.12.2026)**: style z `<style>`, `style=""` i plików `<link rel=stylesheet>` (pobierane po stronie, potem strona układa się jeszcze raz): selektory tag/klasa/id, potomek i dziecko, `@media` (szerokość okna), `!important`; `display` (w tym `none` – znikają ukryte menu i banery), kolory i tła, pogrubienie, kursywa, rozmiar czcionki, `text-align`, `text-decoration`, `list-style:none`, wcięcia, ukryty tekst „sr-only”. `CSS=0` w WEB.CFG wyłącza pobieranie plików stylów.
- **Tabele**: szerokości kolumn z treści (jak w przeglądarkach: najdłuższe słowo i cały tekst), `width`, `colspan`, `border`, `cellpadding`, tła komórek i wierszy, tabele zagnieżdżone.
- **Obrazki (etap C, 31.12.2026)**: własne dekodery GIF, PNG i JPEG (baseline) w przeglądarce; obraz od razu zmniejszany do miejsca na stronie i ditherowany do palety systemu (bez pełnej kopii w pamięci). Na **68040/68060 obrazki są włączone**, na **68030 wyłączone**: zamiast nich ramki z opisem, klik (albo prawy przycisk na obrazku-linku) ładuje jeden obrazek, przycisk **IMG** lub Ctrl+I – wszystkie. `IMAGES=on|off` w WEB.CFG zmienia domyślne. Strona pokazuje się od razu, obrazki dochodzą po kolei (najpierw w karcie na ekranie). Przez proxy z Pillow (`pip3 install pillow`) obrazki WebP, AVIF, progresywny JPEG i przeplatany PNG zamieniają się w zwykły PNG, a na 030 wszystkie są zmniejszane do 640 pikseli i 128 kolorów.
- **HTTPS bezpośrednio z Atari (etap D, 31.12.2026)**: TLS 1.0–1.2 z biblioteką [BearSSL](https://bearssl.org/) (licencja MIT, `third_party/bearssl`), bez proxy. Certyfikaty serwerów sprawdzane względem `\SYSTEM\WEB\CACERTS.BIN` (główne urzędy certyfikacji, robione przy budowaniu przez `tools/mk_web_cacerts.py` z systemowego magazynu certyfikatów macOS) i zegara Atari (nowe wywołanie `ATOS_CALL_DATETIME`); bez zegara daty brane są z nagłówka `Date` pierwszego serwera. Najpierw szyfry ChaCha20 (tańsze od AES na 68030). Łańcuch certyfikatów jest sprawdzany zaraz po uzgodnieniu, przed pokazaniem jakichkolwiek danych; następne połączenia wznawiają sesję.
- **Stan HTTPS (1.01.2027, Hatari):** na 68060 example.com i Wikipedia się wyświetlają. **Na 68030 example.com ładuje się niepewnie** – w jednym przebiegu się wyświetlił, w następnym serwer zamknął połączenie przed odpowiedzią (emulacja 030 działa wolniej niż w czasie rzeczywistym, więc prawdziwy TF536 trzeba dopiero sprawdzić). Do tego czasu na 030 używaj proxy. Strony tylko z TLS 1.3 nadal wymagają proxy. `HTTPS=auto|direct|proxy` w WEB.CFG: `auto` = przez proxy, gdy jest ustawione (szybciej na 030), inaczej bezpośrednio.
- Silnik: tolerancyjny parser HTML (jak w przeglądarkach: brakujące znaczniki końcowe,
  encje, `<head>` bez `</head>`), nagłówki, pogrubienie, kursywa, kod, listy, cytaty, `pre`,
  linie, wyrównanie, linki, formularze jako ramki.
  Polskie litery (UTF-8, ISO-8859-2, Windows-1250), własne czcionki proporcjonalne (DejaVu).
- HTTP/1.1 (chunked, przekierowania, strony błędów) przez nowe wywołania jądra dla aplikacji:
  `ATOS_CALL_NET` 2–7 (DNS i TCP, `include/atos_net.h`).
- **Proxy** na PC/Mac – `tools/atos_web_proxy.py` (sam Python, bez
  dodatkowych pakietów) pobiera stronę po HTTPS i oddaje Atari zwykłe HTTP w UTF-8; w
  `\SYSTEM\WEB.CFG` wpis `PROXY=adres-PC:8080`.
- **Tryb uproszczony** w proxy (`tools/atos_web_simplify.py`): duże strony (portale) trafiają
  na Atari w jednej kolumnie, bez skryptów, reklam i okien o ciasteczkach, z menu na końcu;
  na próbę 380–480 KB kurczy się do 14–75 KB. Link „Oryginal” na górze daje stronę bez zmian,
  `--full` wyłącza upraszczanie, `--simple` wymusza je zawsze. JavaScript nie jest
  wykonywany (stronę główną onet.pl proxy składa samo z kanałów RSS: nagłówek, pasek działów, duży temat
  ze zdjęciem i kafelki; zdjęcia skaluje Pillow, a na Macu bez niego systemowy `sips`); serwisy, które
  odmawiają programom (allegro.pl, wyszukiwarka eBay), nadal nie działają.
- `\SYSTEM\WEB.CFG`: `HOME=` strona startowa, `START=url|url` karty otwierane na starcie,
  `PROXY=host:port`, `CSS=0`, `IMAGES=on|off`, `HTTPS=auto|direct|proxy`.
- Wymaga trybu karty graficznej 8 bpp (ET4000, PCI).

Poprawka po wydaniu obrazu beta5: przeglądarka gubiła czasem końcówkę pobierania, gdy serwer
zaraz zamykał połączenie (np. brakowało zdjęć). Jest już poprawiona w źródłach.

Plan: E – formularze, cache, części w asemblerze.
Test w Hatari: `ATOS-WEB-TEST.command` (`tools/web_test.py`) – strona testowa i 404 przez
HTTP, https://example.com przez proxy, HTTPS wprost z Atari (68060 i 68030).

## Uruchomienie

### A. BIOS ATOS w ROM / EPROM (TF536)
Wypal `bios_mste.bin` do EPROM-u (`$E00000`, 256 KB; dwa układy: `_hi` / `_lo`) i włącz
komputer. BIOS pokazuje listę POST i po 2 s startuje ATOS z dysku C:.
- dowolny klawisz w odliczaniu = menu BIOS-u (F1 setup, F3 lista sprzętu, ...);
- **B** w menu = start poprzedniego jądra (`KERNEL.BAK`);
- **Alt** przy włączaniu = obraz na monitor Shiftera (gdy karta nie pokazuje obrazu).

### B. Z TOS lub EmuTOS w ROM (bez wymiany EPROM-u) – „z restartem”
1. Włącz komputer z TOS/EmuTOS. TOS uruchamia `C:\AUTO\ATOSBOOT.PRG`
   (oryginalny TOS potrzebuje sterownika dysku – inaczej użyj dyskietki startowej).
2. `ATOSBOOT` wczytuje `C:\AUTO\ATOSBIOS.IMG` (BIOS ATOS zlinkowany pod TT-RAM `$01000000`),
   kopiuje go do TT/ALT-RAM, wyłącza cache, MMU i przerwania, **robi reset** i skacze do BIOS-u.
   Działa na 68030 (PMMU) oraz 68040/68060 (MOVEC TC/TT).
3. Od tej chwili komputer startuje jak z BIOS-em ATOS w ROM.
- **Alternate przytrzymany przy starcie** = zostań w TOS/EmuTOS.
- Powrót do TOS: **Desk > Shut down** albo **Restart** w ATOS, a potem wyłącz/włącz komputer albo
  zrestartuj z Alternate przytrzymanym (BIOS w TT-RAM nie przeżywa wyłączenia zasilania).
- EmuTOS w ROM widzi dysk IDE/ACSI sam; dyskietkę uruchomisz klawiszem **A** na ekranie EmuTOS.

### C. Karta Aramis 060 (Flash z loaderem)
Po włączeniu loader pokazuje menu: **1** ATOS BIOS, **2** EmuTOS (z PCI), **3** TOS 2.06,
**R** Recovery (chroniony EmuTOS). Po 2 s startuje **ostatnio wybrany** system; klawisz 1/2/3
zmienia domyślny. Zworka J11 2–3 = Recovery. Wybór obowiązuje też po resecie/restarcie.
- **EmuTOS → ATOS**: wybierz **2**; EmuTOS z PCI pokazuje mostek i kartę graficzną, uruchamia
  `C:\AUTO\ATOSBOOT.PRG` i dalej jak w punkcie B.
- Obraz TOS 2.06 jest własnością Atari i nie jest publikowany – slot 3 wgrywasz sam
  (`mkflash.py --tos` albo `ARAMFLSH.PRG` z poziomu Atari).
Szczegóły Flasha, JTAG i programowania CPLD: repozytorium [Aramis060](https://github.com/vonnegut38/Aramis060).

### Wyłączanie i restart w ATOS
- **Desk > Shut down...** – bezpieczne zamknięcie („IT IS NOW SAFE TO SWITCH OFF”);
- **Desk > Restart...** albo **Ctrl+Alt+Del** – restart;
- po resecie lub zaniku zasilania BIOS w wierszu START robi **DISK CHECK** dysku C:.

---

## Konfiguracja

| Gdzie | Co ustawia |
|---|---|
| menu BIOS (klawisz w odliczaniu) | dysk startowy, opóźnienie startu, sterownik wideo, blitter, język |
| `C:\BIOS.CFG` | zapis ustawień BIOS-u (CRC; uszkodzony = ustawienia domyślne) |
| `\SYSTEM\DESKTOP.CFG` | rozdzielczość (`RES=`), motyw, tapeta, pozycje ikon |
| `\SYSTEM\LOOK.CFG` | wygląd, `FONT=0` = klasyczna czcionka |
| `\SYSTEM\DOCK.CFG`, `LAUNCH.CFG`, `MENU.CFG` | dock, ikony pulpitu, menu |
| `\SYSTEM\DRV\` | sterowniki ładowane, gdy sprzęt jest obecny (ET4000, RADEON*, GF3, dźwięk, USB) |
| `TOS.CFG` w folderze programu TOS | `FULLSCREEN=1`, `MACHINE=STE`, `WRITE=1`, `TTRAM=1` |
| `PROGRAM.SLV` obok programu | `MODE=ST/STE/WINDOW`, łaty kodu (na wzór WHDLoad) |

Pliki `.CFG` edytowane na PC zapisuj z końcem linii **LF**. Opcje z poziomu systemu:
**Options > Settings / Themes / TOS settings / Set preferences**.

---

## Uruchomienie w emulatorze Hatari

W repo są skrypty dla macOS (dwuklik w Finderze), oparte na Hatari z modelem naszego sprzętu
(TF536, VOFA/ET4000; dla Aramis – model karty i PCI z łatek `software/hatari-aramis-pci.patch` repozytorium Aramis060):

| Skrypt (`ATOS 2.1/`) | Co robi |
|---|---|
| `ATOS-DEV.command` | buduje system, tworzy kopię obrazu i uruchamia Hatari (TF536 + ET4000) |
| `ATOS-040.command` | to samo z 68040 |
| `ATOS-PERF.command` | test wydajności z limitami czasu (`work/PERF.TXT`) |
| `ATOS-AB-TEST.command` | test jądra A/B i powrotu do `KERNEL.BAK` |
| `ATOS-040-TEST.command` | test rozruchu na 68040 |
| `ATOS-RELEASE-TEST.command` | test obrazu wydania w trzech maszynach + zrzuty |

Przykład ręcznie (TF536 + ET4000):
```bash
hatari --machine megast --cpulevel 3 --cpuclock 32 --memsize 4 --tf536 on --ttram 64 \
       --graphics-card vofa --gfx-chip et4000 --monitor rgb --mmu on \
       --patch-tos false --tos "ATOS 2.1/build/bios_mste.bin" --ide-master ATOS21_beta3_IDE_ACSI.img
```
Aramis 060 + PCI Radeon 9000 (Hatari z łatkami z repozytorium Aramis060):
```bash
hatari --machine megast --cpulevel 6 --fpu internal --cpuclock 32 --memsize 4 --ttram 64 \
       --tf536 on --mmu off --graphics-card none --aramis-pci on --aramis-pci-card r9k \
       --monitor rgb --patch-tos false --tos "ATOS 2.1/build/bios_mste.bin" \
       --ide-master ATOS21_beta3_IDE_ACSI.img
```
`--aramis-pci-card`: `r9k` (Radeon 9000), `r7k` (Radeon 7000), `gf3` (GeForce3), `vga`, `none`.
Zamiast BIOS-u można podać EmuTOS z PCI (`EMUTOS-ARAMIS-PCI.img`) – wtedy start idzie przez
`C:\AUTO\ATOSBOOT.PRG`. Hatari przyjmuje `--cpuclock` tylko 8/16/32 MHz.

---

## Struktura repozytorium i licencje

| Ścieżka | Zawartość |
|---|---|
| `ATOS 2.1/` | **bieżące źródła**: BIOS (`boot/`, `hw/`, `loader/`, `ui/`, `main.c`), jądro i aplikacje (`system/`), nagłówki, linkery, testy, narzędzia, dokumentacja (`docs/`) |
| `ATOS 2.1/port/` | EmuTOS (upstream + łatki ATOS) dla świata TOS |
| `docs/zrzuty/` | zrzuty ekranu i rendery z tego README |
| `display-demo/`, `commander*/`, `atari-030-port/`, `files-pasted-by-the-user-projekt/` | archiwum wcześniejszych etapów |

- ATOS: **GPL-2.0-or-later**; EmuTOS: GPL-2.0; dmc_unrar: GPL; micromod: licencja w `LICENSES/`.
- Sprzęt Aramis: płytki **CERN-OHL-S-2.0**, CPLD/loader/oprogramowanie GPL-2.0-or-later, dokumentacja
  i rendery CC BY-SA 4.0 (także kopie `docs/zrzuty/aramis_*.jpg`) – szczegóły w `LICENSE.md`
  repozytorium Aramis060.
- W repozytorium i obrazach **nie ma** TOS-a Atari ani gier/programów komercyjnych.
