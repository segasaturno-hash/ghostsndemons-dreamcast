#!/bin/bash
# st2 con inmunidad, camara en 3790 y Arthur colocado al pie de la escalera (control manual, sin piloto)
source ~/dc/kos/environ.sh
export PATH=$HOME/dc/bin:$PATH
cd ~/borc/openbor-dc/engine && make BUILD_DC=1 > build_dc4111.log 2>&1
grep -E 'error|undefined' build_dc4111.log | head
cd ~/borc/dc-2509/tools || exit 1
python3 -I pakadd.py ~/borc/paks/GNDnat2A.PAK ~/borc/paks/GNDladman.PAK data/dcboot.txt=data/levels/st2.txt data/dcdebug.txt=1 data/dcautoup.txt=1 data/dcskip.txt=3700 >/dev/null
ELF=$HOME/borc/openbor-dc/engine/OpenBOR.elf bash make-gdi.sh ~/borc/paks/GNDladman.PAK GHOSTSNDEMONS ~/borc/gdi/ladman 2>&1 | grep -v xorriso | tail -1
ls ~/borc/gdi/ladman
