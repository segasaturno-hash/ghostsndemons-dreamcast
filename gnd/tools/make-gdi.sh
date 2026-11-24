#!/bin/bash
# GDI arrancable (GDEMU, Flycast) con OpenBOR para Dreamcast.
# Uso: tools/make-gdi.sh <juego.pak> <TITULO> <carpeta de salida>
#   pista 1: datos de relleno (300 sectores), pista 2: audio en silencio,
#   pista 3: datos de alta densidad desde el sector 45000 con IP.BIN,
#            1ST_READ.BIN (sin cifrar) y BOR.PAK en la raiz (packfile.c lo busca ahi).
set -e
source ~/dc/kos/environ.sh
SRC=$(cd "$(dirname "$0")/.." && pwd)
PAK=$1; TITLE=${2:-OPENBOR}; OUT=$3
[ -f "$PAK" ] && [ -n "$OUT" ] || { echo "uso: make-gdi.sh <juego.pak> <TITULO> <salida>"; exit 1; }
ELF=${ELF:-$SRC/OpenBOR.elf}   # ELF=... para otro motor (p. ej. la 4111)
[ -f "$ELF" ] || { echo "falta $ELF (make BUILD_DC=1)"; exit 1; }
W=$(mktemp -d)
trap "rm -rf $W" EXIT
mkdir -p $W/cd $W/t1 "$OUT"
rm -f "$OUT"/track*.iso "$OUT"/track*.raw "$OUT"/disc.gdi
sh-elf-objcopy -R .stack -O binary "$ELF" $W/cd/1ST_READ.BIN
cp "$PAK" $W/cd/BOR.PAK
~/dc/kos/utils/makeip/makeip -f -g "$TITLE" -c "OPENBOR DC" -i "GD-ROM1/1" $W/IP.BIN > /dev/null
xorriso -as mkisofs -quiet -C 0,45000 -V "$TITLE" -G $W/IP.BIN -l -o "$OUT"/track03.iso $W/cd
echo "OpenBOR para Dreamcast" > $W/t1/LEEME.TXT
xorriso -as mkisofs -quiet -V "$TITLE" -o $W/t1.iso $W/t1
cp $W/t1.iso "$OUT"/track01.iso
truncate -s $(( 300 * 2048 )) "$OUT"/track01.iso
dd if=/dev/zero of="$OUT"/track02.raw bs=2352 count=300 status=none
{
  echo 3
  echo "1 0 4 2048 track01.iso 0"
  echo "2 450 0 2352 track02.raw 0"
  echo "3 45000 4 2048 track03.iso 0"
} > "$OUT"/disc.gdi
ls -la "$OUT"
