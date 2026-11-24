# Ghosts'n Demons -> Dreamcast (OpenBOR 4111, KOS directo)

Port de Ghosts'n Demons (mod de OpenBOR de BonusJZ) a Dreamcast sobre KOS 2.2.2, sin SDL.
Alfonso "Ryo Suzuki" (SEGASaturno), con ayuda de Claude como asistente de programacion.

**Este repositorio NO contiene datos del juego** (pak, graficos, sonidos ni imagenes de disco).

## Contenido
- Raiz: motor OpenBOR 4111 (base sega-dreamcast/openbor de SiZiOUS) con los cambios para Ghosts'n Demons
  (compatibilidad 2397) y para Dreamcast:
  - `dc/video.c`, `dc/dcsprites.c`, `dc/dclayers.c`: todo el dibujo por el PVR (capas PAL8 en atlas,
    sprites nativos PAL4/PAL8 preparados en PC y residentes en VRAM, bancos de paleta por cuadro).
  - `source/scriptlib`: programas de script compactados en un bloque tras compilar, #import compartidos.
  - `openbor.c`: carga por tramos con precarga anticipada, liberacion de modelos, arranque directo de pruebas
    (`data/dcboot.txt`), mediciones (`data/dcmedir.txt`), registro de cuadros lentos.
- `gnd/tools`: herramientas de PC (pak, sprites nativos `dcsprpak.py`, presupuesto `budget.py`, audio `wavconv.py`,
  `make-gdi.sh`...).
- `gnd/parches`: parches aplicados al motor durante el port.
- `gnd/scripts-prueba`: scripts de compilacion y de prueba en Flycast.

## Compilar
KOS 2.2.2 en `~/dc/kos`: `source ~/dc/kos/environ.sh; make BUILD_DC=1` -> `OpenBOR.elf`.
Pak de sprites nativos: `budget.py <pak> data/levels/st1.txt --json st1.json` y `dcsprpak.py <pak> <salida> st1.json`.
