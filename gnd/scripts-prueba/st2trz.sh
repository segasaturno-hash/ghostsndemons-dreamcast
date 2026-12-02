#!/bin/bash
# st2 inmune desde el principio, con la traza de escaleras (data/dcautoup.txt) pero sin salto, sin piloto y sin colocarlo
cd ~/borc/dc-2509/tools || exit 1
python3 -I pakadd.py ~/borc/paks/GNDnat2A.PAK ~/borc/paks/GNDst2trz.PAK data/dcboot.txt=data/levels/st2.txt data/dcdebug.txt=1 data/dcautoup.txt=1 >/dev/null
ELF=$HOME/borc/openbor-dc/engine/OpenBOR.elf bash make-gdi.sh ~/borc/paks/GNDst2trz.PAK GHOSTSNDEMONS ~/borc/gdi/st2trz 2>&1 | grep -v xorriso | tail -1
ls ~/borc/gdi/st2trz
