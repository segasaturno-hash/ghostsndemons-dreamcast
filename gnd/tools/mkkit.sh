#!/bin/bash
# Monta la parte comun del generador en ~/borc/generador: motor de publicacion listo para disco (dreamcast/)
# y herramientas (herramientas/). No incluye ningun dato del juego.
set -e
source ~/dc/kos/environ.sh
G=~/borc/generador
E=~/borc/openbor-dc/engine/OpenBOR_release.elf
[ -f $E ] || { echo "falta $E (buildrel.sh)"; exit 1; }
mkdir -p $G/dreamcast $G/herramientas
sh-elf-objcopy -R .stack -O binary $E $G/dreamcast/1ST_READ.BIN
SCR=$KOS_BASE/utils/scramble/scramble
[ -x $SCR ] || make -s -C $KOS_BASE/utils/scramble > /dev/null
$SCR $G/dreamcast/1ST_READ.BIN $G/dreamcast/1ST_READ_CDI.BIN
$KOS_BASE/utils/makeip/makeip -f -g "GND" -c "OPENBOR DC" -i "GD-ROM1/1" $G/dreamcast/IP_GDI.BIN > /dev/null
$KOS_BASE/utils/makeip/makeip -f -g "GND" -c "OPENBOR DC" -i "CD-ROM1/1" $G/dreamcast/IP_CDI.BIN > /dev/null
cp ~/borc/dc-2509/tools/{wavconv.py,dcbundle.py,adpcmconv.py,budget.py,dcsprpak.py,pakutil.py,pakedit.py} $G/herramientas/
cp ~/borc/dcwork/gnd2dc.py ~/borc/dcwork/mkdisc.py $G/herramientas/
ls -la $G/dreamcast $G/herramientas | cut -c1-100
# la pagina web (generador/web): mismas herramientas y mismo motor
mkdir -p $G/web/py $G/web/dc
cp $G/herramientas/*.py $G/web/py/
cp $G/dreamcast/* $G/web/dc/
