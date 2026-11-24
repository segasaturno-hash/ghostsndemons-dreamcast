#!/bin/bash
# GDI de prueba de la fase 1: nat (sprites nativos) y old (misma imagen, ruta antigua)
cd ~/borc/dc-2509/tools || exit 1
for n in "$@"; do
  ELF=$HOME/borc/openbor-dc/engine/OpenBOR.elf bash make-gdi.sh ~/borc/paks/GND$n.PAK GHOSTSNDEMONS ~/borc/gdi/$n 2>&1 | grep -v xorriso | tail -1
done
