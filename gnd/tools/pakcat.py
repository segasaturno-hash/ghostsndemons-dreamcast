#!/usr/bin/env python3
"""Muestra un fichero de texto del pak (o las lineas que contienen un patron).
Uso: pakcat.py <pak> <fichero> [patron]"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pakutil import Pak
t = Pak(sys.argv[1]).get(sys.argv[2])
if t is None:
    raise SystemExit('no esta')
t = t.decode('latin-1').replace('\r', '')
if len(sys.argv) > 3:
    for i, l in enumerate(t.split('\n')):
        if sys.argv[3].lower() in l.lower():
            print('%5d: %s' % (i + 1, l))
else:
    print(t)
