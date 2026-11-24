#!/bin/bash
# paks de prueba que arrancan en st1 con cada modo de dcnative.txt y sus GDI
cd ~/borc/dc-2509/tools || exit 1
for m in 1 2 3; do
  python3 -I pakadd.py ~/borc/paks/GNDnat.PAK ~/borc/paks/GNDv$m.PAK data/dcboot.txt=data/levels/st1.txt data/dcnative.txt=$m >/dev/null
  ELF=$HOME/borc/openbor-dc/engine/OpenBOR.elf bash make-gdi.sh ~/borc/paks/GNDv$m.PAK GHOSTSNDEMONS ~/borc/gdi/v$m 2>&1 | grep -v xorriso | tail -1
done
