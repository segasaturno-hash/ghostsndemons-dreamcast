#!/usr/bin/env python3
"""Lista los modelos de models.txt y las imagenes de sus 'frame' (y de los modelos que cargan).
Uso: listframes.py <pak> [modelo...]   (sin modelos: muestra la lista de modelos)"""
import sys, re
sys.path.insert(0, __import__('os').path.dirname(__file__))
from pakutil import Pak, key

pak = Pak(sys.argv[1])
models = {}
for l in pak.get('data/models.txt').decode('latin-1').replace('\r', '').split('\n'):
    t = l.split('#')[0].split()
    if len(t) >= 3 and t[0].lower() in ('load', 'know'):
        models[t[1].lower()] = t[2]
if len(sys.argv) < 3:
    print(' '.join(sorted(models)))
    sys.exit()


def resolve(f):
    k = key(f)
    if pak.has(k):
        return k
    for ext in ('.gif', '.png', '.pcx', '.bmp'):
        if pak.has(k + ext):
            return k + ext
    return None


out = []
for m in sys.argv[2:]:
    path = models[m.lower()]
    txt = pak.get(path).decode('latin-1')
    frames = []
    for l in txt.replace('\r', '').split('\n'):
        t = l.split('#')[0].split()
        if len(t) >= 2 and t[0].lower() in ('frame', 'icon', 'iconpain', 'icondie', 'iconget', 'iconw', 'iconmphigh',
                                             'iconmphalf', 'iconmplow', 'parrow', 'parrow2', 'mask'):
            r = resolve(t[1])
            if r and r not in frames:
                frames.append(r)
    print('%s %s: %d imagenes' % (m, path, len(frames)), file=sys.stderr)
    for f in frames:
        if f not in out:
            out.append(f)
print('\n'.join(out))
