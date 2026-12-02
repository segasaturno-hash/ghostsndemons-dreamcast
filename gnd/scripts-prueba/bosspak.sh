#!/bin/bash
# disco de prueba: arranca directo en el jefe de st2 (st2boss), inmune, SIN piloto (Arthur quieto al principio, camara a la izquierda)
cd ~/borc/dc-2509/tools || exit 1
python3 -I pakadd.py ~/borc/paks/GNDnat2A.PAK ~/borc/paks/GNDbosst.PAK data/dcboot.txt=data/levels/st2boss.txt data/dcdebug.txt=1 >/dev/null
ELF=$HOME/borc/openbor-dc/engine/OpenBOR.elf bash make-gdi.sh ~/borc/paks/GNDbosst.PAK GHOSTSNDEMONS ~/borc/gdi/bosst 2>&1 | grep -v xorriso | tail -1
ls ~/borc/gdi/bosst
