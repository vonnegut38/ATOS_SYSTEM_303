# Co zmieniło się po recenzji (2026-10-25)

Odpowiedź na `TOSBOX-RECENZJA-20261025.md`. Kolejność z §6 recenzji: punkt 1
(matematyka) i 2 (model) zrobione; punkt 3 (MACHINE_ATOS) przygotowany.

## 1. `atos_math.c` — policzone od nowa, z testem hostowym

Potwierdziłem oba błędy z recenzji (symulacja na hoście):

```
stara wersja:  100/7 = 7     640/8 = 15     32000/80 = 127
mnożenie:      640*400 = 256000 na hoście, ale 59392 pod -mshort
```

Nowa wersja: jawne `uint32_t` (wynik nie zależy od szerokości `int`) i klasyczne
dzielenie bit-po-bicie (od MSB). Dodane `__udivsi3`, `__umodsi3`, `__modsi3`
(AES/BDOS ich potrzebują). `tests/test_atos_math.c` (`make check-tosbox-math`)
sprawdza znane przypadki z recenzji + 200 000 losowych par względem natywnych
`*` i `/`, także ze znakiem.

## 2. `trap1`, arena, self-test, sysvary — usunięte razem ze ścieżką „VDI w jądrze"

Zgodnie z §1 i §2.2 recenzji porzuciłem model „VDI wołane z jądra":

- `port/tosbox/atos_vdi_kernel.c` — skasowany,
- `TOSBOX_OBJS` — poza `TOS_OBJS`, żadnych reguł portu w buildzie jądra,
- `system/kernel_main.c` — bez hooka; `KERNEL.SYS` 235 504 B, **zero symboli
  `tosbox`** w obrazie.

Dzięki temu znikają też `trap1() = -32`, arena 24 KB bez zwalniania, zerowe
`V_REZ_HZ/V_REZ_VT/v_planes` i fałszywe sysvary w glue — to były problemy tej
ścieżki, nie portu. `port/tosbox/` zostaje jako **pomiar szwu** (dowód, że VDI
EmuTOS linkuje się bez brakujących symboli) i jako źródło `atos_math.c`.

## 3. Model zapisany (docs/TOSBOX-PLAN-20261025.md §0)

„Świat TOS" = EmuTOS ze źródeł z `MACHINE_ATOS`, osobny obraz, wątek z własną
stroną 0x000–0x800 i VBR; trapy działają natywnie, żadnych nadpisanych bindów;
podmieniamy tylko ekran, timer/VBL, IKBD i dysk. Zapisane też: osobny obraz
(ABI `-mshort` + granica GPL), vendorowanie całego drzewa, GSX należy do AES,
persona zamrożona funkcjonalnie.

Dodane: `port/UPSTREAM` (rewizja `e0f0c23` + lista dozwolonych zmian),
`tools/vendor_emutos.sh` (kopiuje czyste drzewo, odrzuca build-tree, aplikuje
`port/patches/*`), `port/patches/`.

## 4. Persona — §5 recenzji naprawione i zmierzone

- `etv_timer` **50 Hz** (był wołany 4× na tick = 200 Hz), argument `20` na
  stosie jako WORD (jak `bios/vectors.S`), a `tick_int` VDI go czyta,
- callbacki tylko gdy kontekst gościa jest bieżący (`tos_active` i nie
  zaparkowany async); inaczej dług ticków liczony i oddany przy następnym
  ticku w kontekście gościa (limit 8).

Pomiar w Hatari (`TOSTICK`, 400 jednostek `_hz_200` = 2 s): **etv=102, vbl=100,
ratio 1.02** — wcześniej etv=400 (4× za szybko).

## Czego jeszcze nie ma

- `MACHINE_ATOS` w `config.h` + `bios/atos.c` (ekran, timer/VBL) i build obrazu
  świata — punkt 3 recenzji, następny krok.
- Wątek świata z wywłaszczaniem z Timer C (punkt 4).
- Naprawa wyścigu `tos_composite_now()` (persona, §5 recenzji).
