"""Dreamcast (capas PVR): en la pantalla de software, los huecos sin nada llevan el color clave
DC_SCREEN_KEY (ver dc/dclayers.h) y el PVR los deja transparentes. Si una mezcla (sombra, scanlines,
alpha...) cae sobre un hueco, el resultado tiene que seguir siendo el color clave; si no, sale de
color verde. Se anade la comprobacion al principio de cada blend_*32(color1, color2) (color2 = destino).
Uso: patch_blendkey.py <dir engine>"""
import sys, os, re
p = os.path.join(sys.argv[1], 'source', 'gamelib', 'pixelformat.c')
s = open(p, encoding='latin-1').read()
if 'DC_SCREEN_KEY' in s:
    print('ya aplicado'); sys.exit(0)
pat = re.compile(r'(unsigned blend_\w+32\(unsigned color1, unsigned color2\)\n\{\n)')
n = len(pat.findall(s))
s = pat.sub(r'\1#ifdef DC\n    if(color2 == DC_SCREEN_KEY) return color2;\n#endif\n', s)
s = s.replace('#include', '#ifdef DC\n#include "../../dc/dclayers.h"\n#endif\n#include', 1)
open(p, 'w', encoding='latin-1').write(s)
print('funciones:', n)
