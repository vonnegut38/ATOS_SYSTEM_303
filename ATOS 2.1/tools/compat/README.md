# Porównywarka zgodności STE (etap 2, docs/SRODOWISKO-TOS-STE-ANALIZA.md)

1. `compat_run.py` (Mac, Hatari): każdy program z `work/dl_ste/cc` raz na
   wzorcowym STE (Hatari `--machine ste`, 68030, EmuTOS 256 ROM,
   `--debug-except none`) i raz w trybie gry ATOS (Mega ST, karta ATOS030).
   Zrzuty ekranu po 20/35/50 s (wzorzec) i 70/90/110 s (ATOS, ~50 s startu),
   oraz zrzut dziennika zgodności z bloba (params+8 → stan).
   `.compatonly` — tylko wybrane programy; `.compatprogs` — dodatkowe
   (`NAZWA katalog PROGRAM`).
2. `compat_report.py` (VM z PIL): `work/compat/raport.html` i `raport.md` —
   werdykt (panika, ruch obrazu), dźwięk, błędy magistrali poza TOS,
   dostępy do rejestrów DMA, dostępy spoza rejestrów STE, utracone śledzenia.
3. `compat_offs.json` — offsety pól dziennika w `st_mirror_state_t`
   (przeliczyć `work/offs.py` po zmianie struktury).

Skrypty zakładają ścieżki z `work/` (watcher na Macu) — to narzędzie robocze.
