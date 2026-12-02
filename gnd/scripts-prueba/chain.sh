#!/bin/bash
# st2 cerca de la puerta del final -> transicion -> jefe, con piloto, inmune. $1 = pak nativo base (por defecto el nuevo)
BASE=${1:-GNDnat2BA}
cd ~/borc/dc-2509/tools || exit 1
python3 -I pakadd.py ~/borc/paks/$BASE.PAK ~/borc/paks/GNDchain.PAK data/dcboot.txt=data/levels/st2.txt data/dcdebug.txt=1 data/dcauto.txt=1 data/dcskip.txt=5600 >/dev/null
ELF=$HOME/borc/openbor-dc/engine/OpenBOR.elf bash make-gdi.sh ~/borc/paks/GNDchain.PAK GHOSTSNDEMONS ~/borc/gdi/chain 2>&1 | grep -v xorriso | tail -1
ls ~/borc/gdi/chain
