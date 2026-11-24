#!/usr/bin/env python3
"""Cuenta que imagenes son pixel art duplicado 2x exacto (cada pixel logico = bloque 2x2 alineado).
Uso: check2x.py <pak> <lista de imagenes (fichero)>"""
import sys, io, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pakutil import Pak
from PIL import Image

p = Pak(sys.argv[1])
tot = dbl = 0
bad = []
for n in open(sys.argv[2]).read().split():
    im = Image.open(io.BytesIO(p.get(n)))
    W, H = im.size
    d = im.tobytes()
    ok = W % 2 == 0 and H % 2 == 0
    for y in range(0, H - 1, 2):
        if not ok:
            break
        r0 = d[y * W:(y + 1) * W]
        r1 = d[(y + 1) * W:(y + 2) * W]
        if r0 != r1 or any(r0[x] != r0[x + 1] for x in range(0, W - 1, 2)):
            ok = False
    tot += 1
    dbl += ok
    if not ok:
        bad.append('%s %dx%d' % (n, W, H))
print('imagenes', tot, 'duplicadas 2x exactas', dbl)
print('\n'.join(bad[:20]))
