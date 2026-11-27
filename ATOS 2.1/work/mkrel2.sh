set -eo pipefail   # a failed image build must not copy the old image into the release
cd "$HOME/mnt/Documents/Deepseek_test/ATOS 2.1"; rm -rf $HOME/rel/stage
python3 tools/mk_release_image.py --source ../ATOS_AKTUALNY/ATOS.img --build build --out $HOME/rel/ATOS21_beta2_IDE_ACSI.img --stage $HOME/rel/stage --version 2.1-beta2 --changes docs/BETA2-ZMIANY.TXT --readme docs/BETA2-CZYTAJ.TXT --extra '\GAMES\FASTER='"$PWD/work/upgame/FASTER" 2>&1 | grep -E "WYNIK|GOTOWE|blad"
cp --sparse=always $HOME/rel/ATOS21_beta2_IDE_ACSI.img ../OBRAZY_ATOS_2.1-beta2/ && cmp $HOME/rel/ATOS21_beta2_IDE_ACSI.img ../OBRAZY_ATOS_2.1-beta2/ATOS21_beta2_IDE_ACSI.img && echo copied
