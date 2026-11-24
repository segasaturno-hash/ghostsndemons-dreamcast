#!/bin/bash
# prepgdi.sh <nombre> <args de preptex...>: pak de prueba + GDI en ~/borc/gdi/<nombre>
N=$1; shift
IMGS="data/chars/artur/01.png data/chars/artur/02.png data/chars/artur/03.png data/chars/artur/04.png data/chars/artur/05.png data/chars/artur/03b.png data/chars/artur/04b.png"
cd ~/borc/dc-2509/tools || exit 1
python3 -I preptex.py ~/borc/paks/GNDbun.PAK ~/borc/paks/prep_$N.pak --paleta data/chars/artur/01.png "$@" $IMGS || exit 1
[ -n "$NOGDI" ] && exit 0
[ -n "$BUILD" ] && bash /mnt/c/Users/alfon/AppData/Local/Temp/claude/387c7e02f1371951/029219a2-276b-41af-9015-301f2840f6b6/scratchpad/build.sh
ELF=$HOME/borc/openbor-dc/engine/OpenBOR.elf bash ~/borc/dc-2509/tools/make-gdi.sh ~/borc/paks/prep_$N.pak GHOSTSNDEMONS ~/borc/gdi/$N 2>&1 | grep -v xorriso | tail -1
