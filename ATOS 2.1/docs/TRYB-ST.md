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

W Hatari tryb ST wymaga `--monitor rgb --mmu on`: przy `--mono` Hatari zawsze
zwraca wysoką rozdzielczość z $FF8260, więc lustro nie widzi trybu gry.  Pulpit
ATOS w Hatari z `--monitor rgb` nie przyjmuje kliknięć (do zbadania), dlatego
normalne launchery zostają przy `--mono`, a gra ma osobny launcher
URUCHOM-YOOMP-ST.command z obrazem work/atos-gry.img (\SYSTEM\STMODE.GO,
work/mk_gry.py) - ATOS od razu przechodzi w tryb ST i startuje Yoomp.
Joystick w porcie 1: strzałki, ogień = lewy Option/Alt (work/atos-joy.cfg).

Gry na obrazie: work/games/<NAZWA> -> `\GAMES\<NAZWA>` (work/mk-games.sh,
wołany z mk-aurora.sh i mk-merged.sh).  Obecnie: YOOMP (freeware,
Dekadence, rozpowszechniany bez zmian razem z YOOMP.TXT).

Test bez pulpitu: `\SYSTEM\STMODE.GO` = `C C:\GAMES\YOOMP\YOOMP.PRG`
(work/stmode.txt + work/mk_sttest.py -> work/st-test.img).
