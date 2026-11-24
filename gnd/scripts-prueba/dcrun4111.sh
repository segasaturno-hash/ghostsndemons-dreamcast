#!/bin/bash
# Compila la 4111 para Dreamcast (con nuestros parches) y genera el GDI de prueba
PAK=${1:-/home/alfon/borc/run4111/Paks/GND.PAK}; N=${2:-prueba4111}
cd ~/borc/openbor-dc/engine || exit 1
source ~/dc/kos/environ.sh
export PATH=$HOME/dc/bin:$PATH
[ -f version.h ] || { ./version.sh >/dev/null 2>&1; sed -i 's/VERSION_BUILD ""/VERSION_BUILD "4111"/' version.h; }
make BUILD_DC=1 > build_dc4111.log 2>&1 || { echo "FALLO compilando"; grep -E ': (fatal )?error|undefined' build_dc4111.log | head -15; exit 1; }
ls -la --time-style=+%T OpenBOR.elf
ELF=$PWD/OpenBOR.elf bash ~/borc/dc-2509/tools/make-gdi.sh "$PAK" GHOSTSNDEMONS ~/borc/gdi/$N 2>&1 | grep -v xorriso | tail -2
