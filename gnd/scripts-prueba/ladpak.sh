#!/bin/bash
# prueba de escaleras st2: ladpak.sh <skip camara>
SK=${1:-3500}
source ~/dc/kos/environ.sh
export PATH=$HOME/dc/bin:$PATH
cd ~/borc/openbor-dc/engine && make BUILD_DC=1 > build_dc4111.log 2>&1
grep -E 'error|undefined' build_dc4111.log | head
cd ~/borc/dc-2509/tools || exit 1
python3 -I pakadd.py ~/borc/paks/GNDnat2A.PAK ~/borc/paks/GNDlad.PAK data/dcboot.txt=data/levels/st2.txt data/dcdebug.txt=1 data/dcauto.txt=1 data/dcautoup.txt=1 data/dcskip.txt=$SK >/dev/null
ELF=$HOME/borc/openbor-dc/engine/OpenBOR.elf bash make-gdi.sh ~/borc/paks/GNDlad.PAK GHOSTSNDEMONS ~/borc/gdi/lad 2>&1 | grep -v xorriso | tail -1
ls ~/borc/gdi/lad
