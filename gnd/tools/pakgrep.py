#!/usr/bin/env python3
"""Busca palabras en los ficheros de texto del pak (.c, .h, .txt) y cuenta en cuales aparecen.
Uso: pakgrep.py <pak> <palabra>..."""
import sys, os, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pakutil import Pak, key
p = Pak(sys.argv[1])
words = sys.argv[2:]
hits = {w: [] for w in words}
for name, st, sz in p.ents:
    k = key(name)
    if not k.endswith(('.c', '.h', '.txt')):
        continue
    t = p.data[st:st + sz].decode('latin-1')
    for w in words:
        n = len(re.findall(r'\b%s\b' % re.escape(w), t, re.I))
        if n:
            hits[w].append('%s (%d)' % (k, n))
for w in words:
    print('%s: %d ficheros %s' % (w, len(hits[w]), ', '.join(hits[w][:8])))
