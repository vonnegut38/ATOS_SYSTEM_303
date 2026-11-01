# Kopia zapasowa: rozmowy i praca — dysk ADATA (2026-11-01)

Wykonane na prośbę użytkownika: **pełna kopia rozmów i pracy** na dysk
zewnętrzny `ADATA SE880 1`.

## Co jest na dysku

| katalog / plik | zawartość | rozmiar |
|---|---|---|
| `praca/` | całe drzewo `/Users/xxx/Documents/Deepseek_test` (źródła ATOS 2.1, obrazy testowe, dokumentacja, repo git) | ~16 GB |
| `rozmowy/sessions/` | transkrypty sesji DSH dla tego projektu (`~/.dsh/sessions/--Users-xxx-Documents-Deepseek_test--`) | 224 MB |
| `rozmowy/attachments/` | załączniki z rozmów (zrzuty, obrazy zrzutów ekranu) | 1,7 GB |
| `praca-20261101.bundle` | pełny bundle git (`--all`) całego repo | 30 MB |
| `backup.log`, `backup2.log` | logi kopiowania | — |

## Stan pracy w chwili kopii

- `HEAD` = `2f954bc` — „Stardust: przyczyna - launcher mono; dodany
  URUCHOM_ATOS_GRY (rgb + mmu on)"
- commitów w historii: **273**
- data commita: 2026-10-31 22:27 (+01:00)

## Najważniejsze dokumenty w `praca/ATOS 2.1/docs/`

- `STAN-20261031.md` — przegląd stanu po sesji Codex-a, uwagi operacyjne Hatari,
  kamień milowy „TOS w oknie", sprawdzenie Stardusta
- `TOSBOX-MAPA-PAMIECI-20261027.md` — mapa pamięci, 29 pomiarów, sprostowania
- `TOSBOX-ANALIZA-ec4eaec-20261028.md` — analiza zewnętrzna (tryby ST / PMMU)
- `TRYB-ST.md` — tryb wyłączny ST (gry), wymagania maszyny (TT-RAM!)

## Jak odtworzyć repo z bundle

```
git clone praca-20261101.bundle ATOS-repo
```

## Uwagi

- Kopiowanie: `ditto` (zachowuje metadane macOS). Pierwsza próba `rsync`
  nie powiodła się, bo ten system ma `openrsync` bez opcji `--info`.
- Obrazy `.img` w `praca/ATOS 2.1/work/` to obrazy testowe (klony APFS u źródła;
  po skopiowaniu zajmują pełny rozmiar).
