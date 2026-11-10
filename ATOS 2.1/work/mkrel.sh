cd "$HOME/mnt/Documents/Deepseek_test/ATOS 2.1"; rm -rf $HOME/rel/stage
python3 tools/mk_release_image.py --source ../ATOS_AKTUALNY/ATOS.img --build build --out $HOME/rel/ATOS21_beta1_IDE_ACSI.img --stage $HOME/rel/stage --readme docs/BETA1-CZYTAJ.TXT --extra '\GAMES\FASTER='"$PWD/work/upgame/FASTER" 2>&1 | grep -E "WYNIK|GOTOWE|blad"
cp --sparse=always $HOME/rel/ATOS21_beta1_IDE_ACSI.img ../OBRAZY_ATOS_2.1-beta1/ && cmp $HOME/rel/ATOS21_beta1_IDE_ACSI.img ../OBRAZY_ATOS_2.1-beta1/ATOS21_beta1_IDE_ACSI.img && echo copied
