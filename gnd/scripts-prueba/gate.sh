#!/bin/bash
# st2 inmune, cerca de la puerta del final (camara 5600), paquete nativo st2+jefe, trazas de dibujo/jefe; control manual
cd ~/borc/dc-2509/tools || exit 1
python3 -I pakadd.py ~/borc/paks/GNDnat2BA.PAK ~/borc/paks/GNDgate.PAK data/dcboot.txt=data/levels/st2.txt data/dcdebug.txt=1 data/dcskip.txt=5200 >/dev/null
ELF=$HOME/borc/openbor-dc/engine/OpenBOR.elf bash make-gdi.sh ~/borc/paks/GNDgate.PAK GHOSTSNDEMONS ~/borc/gdi/gate 2>&1 | grep -v xorriso | tail -1
ls -la --time-style=+%T ~/borc/gdi/gate/track03.iso
