#!/bin/bash
# compila el motor DC y muestra errores/avisos relevantes
cd ~/borc/openbor-dc/engine || exit 1
source ~/dc/kos/environ.sh
export PATH=$HOME/dc/bin:$PATH
make BUILD_DC=1 > build_dc4111.log 2>&1
grep -E 'error|implicit|undefined|incompatible' build_dc4111.log | head -25
ls -la --time-style=+%T OpenBOR.elf
