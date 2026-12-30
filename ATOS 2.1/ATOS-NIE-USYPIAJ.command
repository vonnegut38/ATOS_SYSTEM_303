#!/bin/zsh
# Mac nie zasypia i nie gasi ekranu przez 10 godzin (praca nocna). Zamknij okno Terminala, zeby przerwac.
echo "caffeinate: Mac nie zasnie do $(date -v+10H '+%H:%M')"
caffeinate -dimsu -t 36000
