#!/bin/zsh
set -eu
# ATOS na Mega ST + PAK68/3 (68030, 32 MHz) + FRAK/1 (16 MB TT-RAM) + ET4000 (VOFA).
# W Hatari PAK68/3 = ta sama karta 030 z 32-bitowym Fast-RAM pod 0x01000000
# co TF536 (opcja --tf536), tylko z 16 MB.  ATOS sam wybiera wtedy uklad
# pamieci 16 MB (WORLD16.IMG, STTOS16.IMG).  Dysk zostaje na IDE: PAK nie ma
# IDE, ale start ATOS z ACSI w Hatari jeszcze nie dziala (patrz notatka).
cd -- "${0:A:h}"
mkdir -p logs
exec ./hatari -c ./hatari.cfg --machine megast --cpulevel 3 --cpuclock 32 --memsize 4 --ttram 16 --tf536 on --graphics-card vofa --gfx-chip et4000 --monitor rgb --mmu on --cpu-exact off --compatible off --fast-forward off --ide-master ./ATOS.img --tos ./BIOS.bin --patch-tos false --statusbar false --borders false --zoom 1 --sound 44100 --natfeats on --confirm-quit false --disable-video off --window --grab --acsi 0=none --acsi 1=none --acsi 2=none --acsi 3=none --acsi 4=none --acsi 5=none --acsi 6=none --acsi 7=none --log-file ./logs/hatari.log "$@" >./logs/console.log 2>&1
