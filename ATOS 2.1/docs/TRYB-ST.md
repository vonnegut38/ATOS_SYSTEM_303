# Tryb wyłączny ST (gry pełnoekranowe)

Gry, które same programują układy ST (Shifter, MFP, YM, przerwania), nie
działają w oknie świata TOS.  ATOS oddaje im wtedy całą maszynę:

1. Program z folderu, w którym `TOS.CFG` zawiera linię `FULLSCREEN=1`,
   uruchomiony z pulpitu (`world_request_run`, system/world.c) albo przez
   syscall 92 (`ATOS_CALL_ST_EXCL`, a0 = ścieżka), trafia do
   `st_excl_start()` (system/st_excl.c).
2. Jądro ładuje `\SYSTEM\STTOS.IMG` (EmuTOS w RAM, `-DATOS_EXCL`, budowany
   przez work/build_sttos.py) i wpisuje parametry pod 0x03F08000
   (ścieżka programu od +0x80).
3. W TT-RAM zostaje blob lustra (system/st_mirror*.c/S): tablica VBR z
   trampolinami, po każdym VBL gry kopiuje ekran Shiftera na ET4000
   (640x480x16, niska rozdzielczość podwojona), co drugą ramkę.
   Drzewo PMMU: lustro 24-bitowe i pusta strona pod ROM 0xFC0000-0xFEFFFF.
4. EmuTOS widzi dysk ATOS jako C: (poprawka `hd_siz == 0` w bios/disk.c),
   ustawia katalog programu i robi `Pexec`.  Po wyjściu z programu - albo
   po resecie Hatari - wraca ATOS.

W Hatari tryb ST wymaga `--monitor rgb --mmu on` (przy `--mono` Hatari zawsze
zwraca wysoką rozdzielczość z $FF8260).  Launchery URUCHOM-ATOS-* tak startują.
Pulpit z monitorem kolorowym nie przyjmował kliknięć: jądro włączało sesje (a z
nimi pompę myszy, ksessions_pump) tylko przy Shifterze mono - poprawione,
z kartą VOFA sesje działają zawsze (system/kernel_main.c).
Uruchomienie: My Atari > C: > GAMES > YOOMP > YOOMP.PRG (dwuklik).
Joystick w porcie 1: strzałki, ogień = prawy Shift (work/atos-joy.cfg; lewy
Alt musi zostać klawiszem Alt dla Alt+F4).

## Wyjście z gry: Alt+F4

Działa w każdej grze trybu ST.  Blob lustra przejmuje przerwanie ACIA
klawiatury (wektor MFP 0x118, st_mirror_entry.S `acia_entry`): najpierw
obsługa programu, potem `mirror_acia()` czyta bajt, który program właśnie
odebrał (6850 trzyma ostatni bajt), pomija pakiety myszy/joysticka i śledzi
Alt (0x38/0xB8) + F4 (0x3E).  W następnym VBL `mirror_dialog()` przy
zamaskowanych przerwaniach wycisza YM, pokazuje na karcie pytanie i czyta
ACIA sam (pytanie po angielsku: "End the game and return to ATOS?"):
**Y** (lub Z) - instrukcja RESET (zeruje MFP, YM, IKBD, FDC, jak przycisk
reset; bez niej start BIOS-u wisiał na timerach gry) i zimny start ROM-u,
czyli powrót do ATOS;
**N** lub Esc - dźwięk, paleta i obraz wracają, gra rusza dalej.
Ograniczenia: gry, które czytają klawiaturę bez przerwania ACIA albo
przestawiają bazę wektorów MFP, nie zobaczą skrótu.

Gry na obrazie: work/games/<NAZWA> -> `\GAMES\<NAZWA>` (work/mk-games.sh,
wołany z mk-aurora.sh i mk-merged.sh).  Obecnie: YOOMP (freeware,
Dekadence, rozpowszechniany bez zmian razem z YOOMP.TXT).

Test bez pulpitu: `\SYSTEM\STMODE.GO` = `C C:\GAMES\YOOMP\YOOMP.PRG`
(work/stmode.txt + work/mk_sttest.py -> work/st-test.img).

## Tryb STE (TOS.CFG `MACHINE=STE`)

Mega ST nie ma rejestrów STE.  W trybie STE drzewo PMMU dostaje 256-bajtowe
strony w obszarze I/O, a strony $FF8200 (Shifter), $FF8900 (DMA dźwięku,
microwire) i $FF9200 (joypady) są mapowane na strony RAM w TT-RAM
("rejestry-cienie", st_excl.c).  Programy czytają i piszą je z pełną
prędkością, bez wyjątków; EmuTOS sam wykrywa STE (`_MCH` = STE, `_VDO` = STE,
`_SND` z DMA).  Raz na ramkę `ste_sync()` (st_mirror.c) przepisuje do
prawdziwego Shiftera adres ekranu, 50/60 Hz i rozdzielczość, odświeża bajty
licznika obrazu i liczy pozycję DMA (dźwięk idzie donikąd - docelowo STM32).
Lustro bierze z cieni: młodszy bajt adresu ($820D), szerokość linii ($820F),
płynny przesuw ($8265/$8264) i paletę 4096 kolorów.

Ograniczenia: licznik obrazu ($8205-09) ma wartość z ostatniego VBL (kod
czekający na promień na liczniku nie zadziała); zmiany palety w trakcie
ramki (rastry) nie są widoczne (poza jednym podziałem ekranu, niżej); DMA nie generuje przerwania końca ramki
(Timer A / GPIP7).

Microwire ($8922): rejestr danych zeruje się w każdym VBL (na STE wysuwa
się do zera w 16 us; programy na to czekają).

RAM-TOS siedzi w TT-RAM (0x03800000, port/emutos emutos.ld z ATOS_EXCL): w
ST-RAM zajmuje tylko 6,4 KB (zmienne systemowe i .low_stram), jak TOS z ROM-u.
Wcześniej leżał od 0x2140 i dema STE, które traktują pamięć od ~$10000 jako
swoją, nadpisywały go.  Bez ekranu powitalnego i bez puli Alt-RAM.
Lustro rysuje tylko linie mieszczące się w ST-RAM (phystop).

Sprawdzone: demo Stardust (Daze Marketing 1994, sekwencja warp, wolno
rozpowszechniane) - \GAMES\STARDUST\TUNNEL.PRG: działa, sterowanie
joystickiem, przewijanie sprzętowe STE, dolny pasek (wynik, ENERGY).

Podział ekranu (2026-11-04): pasek pod obrazem demo robi przez Timer B, który
w połowie ramki zapisuje licznik obrazu ($8205-09 = 0x6678c od linii 188),
zeruje $820F/$8265 i ustawia inną paletę.  W trybie STE wektor Timer B
(VBR 0x48, adres 0x120) idzie przez blob: `mirror_tb_pre` (przed obsługą
programu: licznik prawdziwego Shiftera, bajty licznika w cieniu, paleta),
potem obsługa programu bez zmian, potem `mirror_tb_post` - jeśli program
zapisał licznik, zapamiętuje pierwszy taki podział w ramce: linię (z
licznika prawdziwego Shiftera, który biegnie dalej po swojemu), nowy adres,
$820F/$8265/$8264, paletę przed i po.  Lustro rysuje linie powyżej podziału
od adresu ekranu z paletą sprzed podziału, a od linii podziału - od nowego
adresu.  Karta ma jedną paletę 16 kolorów, więc pasek dostaje najbliższe
kolory obrazu nad nim (palette_map).  Podział trzyma się do 8 ramek bez
nowego (demo w 25 fps i lustro co druga ramka nie zawsze trafiają na ramkę
z podziałem).

Test: \GAMES\STETEST\STETEST.PRG (system/stetest.c) - 15 odcieni rampy i
znacznik przesunięty o 8 pikseli na środek ekranu.
Uwaga: najpierw próbowałem przechwytywać te strony wyjątkami MMU (strona
nieważna + dokończenie dostępu przez bufor danych ramki 68030, DF = 0);
emulacja MMU w Hatari zapętla wtedy instrukcję, stąd cienie w RAM.


## Szybkość w Hatari (2026-11-04)

Pomiary (licznik VBL Hatari na sekundę zegara ściennego, Mac i9):
- 68030 dokładny cyklowo (`--cpu-exact on`) + MMU: 12-28% czasu rzeczywistego,
  bez dokładności cyklowej: 100%.  Launcher gier (`URUCHOM_ATOS_GRY.command`)
  ma teraz `--cpu-exact off --compatible off`.
- Emulowany TF536 wykonuje ~2 mln instrukcji/s (każdy dostęp liczony jak
  szyna ST 8 MHz): pusta pętla 8000 obrotów = 20 ms.  Programowe lustro
  ekranu 320x200 kosztowało ~77 ms na klatkę i zabierało grze cały procesor.
- Dlatego w Hatari lustro robi host: NatFeat `NF_ATOS_STMIR` (nasz fork,
  src/debug/natfeats.c) - ta sama konwersja co mirror_low_ste (przesuw,
  szerokość linii, mapa kolorów, podwojenie pikseli).  st_excl.c sprawdza go
  przy starcie (ksnd_nf_probe); jest -> lustro co klatkę (50 fps), brak
  (prawdziwy sprzęt) -> pętle 68k jak dotąd.
- Lustro rysuje z IPL 3 na własnym stosie w TT-RAM; VBL zagnieżdżony w
  rysowaniu robi tylko synchronizację - program nie gubi ramek VBL.
- Uwaga sprzętowa: macOS zgłaszał `CPU_Speed_Limit = 47` (i9 dławiony).
- Klatki gry (2026-11-05): Stardust w VBL wpisuje licznik obrazu ($8205-09)
  = początek klatki; liczymy jego zmiany na VBL.  Zwykłe STE w Hatari
  (68000 8 MHz, work/ref_fps.py, --trace video_ste): 28,2 klatki/s.
  ATOS tryb STE (licznik cflips w stanie lustra): 28,8 i 26,8 klatki/s
  w dwóch oknach po 1082 VBL, emulacja w czasie rzeczywistym, lustro
  50 klatek/s.
- Powtórka 2026-11-05 po schłodzeniu Maca (CPU_Speed_Limit = 100): te same
  wyniki (28,2 STE / 28,8 i 26,8 ATOS, emulacja deterministyczna).  Zapas
  hosta (fast-forward, work/ref_speed_ff.py): 68030 + MMU bez dokładności
  cyklowej 11x czasu rzeczywistego, z dokładnością cyklową tylko 33%.

## Start gry bez ekranu EmuTOS (2026-11-05)

Dwuklik programu z TOS.CFG FULLSCREEN=1 (np. ikona STARDUST na pulpicie =
skrót z LAUNCH.CFG do \GAMES\STARDUST\TUNNEL.PRG) przełącza w tryb ST.
Karta pokazuje wtedy "Starting STARDUST..." (nazwa katalogu programu), a
EmuTOS startuje za nim: lustro nic nie rysuje, dopóki EmuTOS nie zapisze
flagi params+5 tuż przed Pexec programu (port/emutos bios.c) i program nie
zmieni adresu ekranu albo palety (najpóźniej 3 s po starcie, 15 s w ogóle).

## Dźwięk DMA STE (2026-11-05)

Mega ST nie ma DMA dźwięku; jego rejestry są w stronie RAM ($FF8900).  Raz
na VBL lustro przesuwa pozycję DMA o to, co STE zagrałoby w tej klatce
(dokładnie: reszta częstotliwości przechodzi na następną klatkę, pętla
przeładowuje start/koniec jak STE) i oddaje te bajty "akceleratorowi":
w Hatari NatFeat NF_ATOS_DMASND (debug/natfeats.c) - przepróbkowanie do
częstotliwości wyjścia i miks z YM w czasie emulowanym (sound.c), bez
dryfu zegara.  Microwire (LMC1992): z rejestru danych i maski składana jest
komenda; master (0..40), lewy/prawy (0..20) ustawiają wzmocnienie.
Sprawdzone: Stardust gra muzykę 25 kHz stereo (work/drive/stardust-dzwiek.wav).
Na prawdziwym sprzęcie to samo pójdzie do ESP32 (protokół ATOS Sound, łącze
jeszcze do zrobienia).  Brak: przerwanie końca bufora DMA (Timer A/GPIP7),
bas/sopran LMC1992, miks YM->LMC.  Zmiany w Hatari: docs/hatari-nf-atos-stmir.patch.

## Wymagania maszyny (pomiary 2026-10-31)

Tryb ST (także `MACHINE=STE`) wymaga maszyny **z TT-RAM**: tablica hosta jądra
i okno świata leżą pod stałymi adresami powyżej `0x01000000`.  Sprawdzone:

| konfiguracja Hatari | wynik |
|---|---|
| `--machine megast --ttram 64 --tf536 on --monitor rgb --mmu on` | **działa**: Stardust (`CS C:\GAMES\STARDUST\TUNNEL.PRG`) rysuje intro i animuje tunel w 50 Hz |
| `--machine ste --ttram 64 --monitor rgb --mmu on` | **nie działa**: STE nie dostaje TT-RAM (Hatari ignoruje `--ttram` dla STE, status pokazuje `4MB STE`), więc jądro dostaje bus error |

Tryb STE jest emulowany **wewnątrz świata** (strony MMU za `0xFF8200`,
`0xFF8900`, `0xFF9200` w `system/st_excl.c`), a nie przez maszynę STE Hatari.
Do uruchomienia potrzebny jest MegaST+TF536 (albo TT).

Od 2026-10-31 jądro zamiast bus erroru wypisuje:

```
ATOS REQUIRES TT-RAM (4-64 MB).
THIS MACHINE REPORTS NONE - CANNOT START.
```

(przyczyna: pierwsza instrukcja `kernel_main` pisała licznik diagnostyczny pod
`0x03F00404`, czyli w TT-RAM - usunięte).

## FASTER (2026-11-07) i wykrywanie monitora

FASTER (Jonathan Thomas, 2024, freeware, STE) w \GAMES\FASTER (LEMANS.PRG,
TOS.CFG: FULLSCREEN=1, MACHINE=STE) wpadał w pętlę restartów RAM-TOS.
Przyczyna: EmuTOS w VBL sprawdza zmianę monitora (screen.c) i na STE odwraca
bit GPIP7, gdy DMA dźwięku gra (na STE ten bit jest XOR-owany z "sound
active").  U nas rejestry DMA to cień w RAM na Mega ST, MFP podaje zwykły
bit monitora - po starcie dźwięku EmuTOS widział "mono", wołał swv_vec i
restartował się.  Poprawka: w buildzie ATOS_EXCL bez odwracania.  Gra działa
(tryb demo, jazda, HUD); kolory mapowane na 16 kolorów karty.

## 256 kolorów i paleta per linia (2026-11-07)

W Hatari (NatFeat NF_ATOS_STMIR) tryb STE ustawia kartę na 640x480x8
(chunky) zamiast 16 kolorów.  Hooki Timer B (mirror_tb_pre/post) notują
każdą zmianę palety przez handler programu jako pasek od linii z licznika
obrazu (do 48 pasków na klatkę).  Każdy kolor STE (4096) dostaje własny
indeks karty (pamięć podręczna c_idx, DAC pisany tylko dla nowych kolorów;
po zapełnieniu 255 indeksów - od nowa w następnej klatce).  Host rysuje
linie z mapą koloru danego paska (pod-wywołanie 1), średnią i wysoką
rozdzielczość - pod-wywołanie 2.  Na prawdziwym sprzęcie (bez NatFeat)
zostaje 16 kolorów i pętle 68k.  Hatari: docs/hatari-natfeats-atos.c.txt
(kopia src/debug/natfeats.c).  FASTER: niebo z gradientem, czerwony
samochód, zielone drzewa - wcześniej cały ekran w kolorach dolnego paska.

## ESC ESC i wyjście bez restartu (2026-11-07)

Dwa naciśnięcia ESC w ciągu ~0,7 s (albo Alt+F4) pokazują "EXIT TO ATOS?
Y / N".  N lub Esc - gra rusza dalej; Y - powrót na pulpit ATOS bez
restartu.  Także koniec programu (Pexec wraca w RAM-TOS, port/emutos
bios.c) wraca tą drogą.

Jak: st_excl.c przed startem przydziela w TT-RAM st_resume_t i bufory na
ST-RAM (8..phystop) i okno RAM-TOS (beg..beg+rozmiar+1 MB), zapisuje
rejestry Shiftera, MFP, RAMDAC i tryb karty.  launch (st_mirror_entry.S)
zapisuje kontekst jądra (d2-d7/a2-a6, SP, USP, SR, VBR, CACR, TC, CRP, TT0,
TT1) i kopiuje pamięć.  resume_entry (blob +32): MMU off, MFP wyciszony,
pamięć z powrotem, MMU/VBR/CACR/rejestry jądra, rts z launch z d0 = 1.
st_excl_resume(): Shifter, YM, MFP (Timer C = 192), reset ACIA i IKBD,
kernel_preemption_enable, tryb karty i RAMDAC, kblock_cache_clear (gra
mogła pisać na dysk), zwolnienie pamięci, odmalowanie pulpitu.  Bez
pamięci na kopię - jak dawniej restart.  Ograniczenie: gra przerwana w
trakcie operacji dyskowej może zostawić kontroler w złym stanie.

## Pełny Stardust (RUNME.TOS) na Macu

W katalogu gry `TOS.CFG` z `HOST_PROFILE=STARDUST` kieruje `RUNME.TOS`
do osobnego Hatari w trybie STE, z Atari TOS 2.06 i 4 MB ST-RAM.
Pulpit ATOS pozostaje otwarty. Strzałki obsługują joystick, a X to Fire.
`TUNNEL.PRG` to osobne demo.

W trybie okienkowym loader HAGA odczytuje zerową kopię konfiguracji pamięci
pod `$424`. W wyłącznym trybie STE przechodzi test pamięci, ale czeka na
zmianę `$FF8209` przy zablokowanych przerwaniach. Profil Mac używa natywnego
Shiftera Hatari, więc licznik zmienia się podczas wykonywania pętli.

Launcher ATOS uruchamia `atos_stardust_host.py` obok `STARDUST.command`.
Skrypt odbiera stałe żądanie `STARDUST.RUN` z katalogu dysku Z:.
`tools/install_stardust_shortcut.py` ustawia profile i skrót w obrazie
ATOS, gdy obraz jest odłączony od emulatora.
