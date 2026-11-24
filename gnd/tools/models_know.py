#!/usr/bin/env python3
"""Genera un models.txt para Dreamcast: los modelos 'load' que no hacen falta desde el principio
pasan a 'know' (el motor los carga al llegar al nivel que los crea).

Siguen en 'load':
  - los de tipo player (el motor exige tenerlos cargados para crear al jugador),
  - los que algun script o @cmd nombra entre comillas (spawn por script: deben estar cargados),
  - los indicados con --keep.
Uso: models_know.py <pak> <salida models.txt> [--keep nombre ...] [--report]
"""
import sys, re, struct, os

def read_pak(path):
    data = open(path, 'rb').read()
    toff = struct.unpack_from('<I', data, len(data) - 4)[0]
    ents, p = {}, toff
    while p + 12 <= len(data) - 4:
        ln, st, sz = struct.unpack_from('<III', data, p)
        if ln == 0: break
        n = data[p + 12:p + ln].split(b'\0')[0].decode('latin-1').replace('\\', '/').lower()
        ents[n] = (st, sz); p += ln
    return data, ents

def get(data, ents, name):
    e = ents.get(name.replace('\\', '/').lower())
    return data[e[0]:e[0] + e[1]].decode('latin-1') if e else None

a = sys.argv[1:]
pak, out = a[0], a[1]
keep = set(); report = '--report' in a
if '--keep' in a:
    i = a.index('--keep') + 1
    while i < len(a) and not a[i].startswith('--'):
        keep.add(a[i].lower()); i += 1
data, ents = read_pak(pak)
models_txt = get(data, ents, 'data/models.txt')
lines = models_txt.replace('\r\n', '\n').split('\n')
decl = []   # (indice linea, cmd, nombre, ruta)
for i, l in enumerate(lines):
    s = l.split('#')[0].split()
    if len(s) >= 3 and s[0].lower() in ('load', 'know'):
        decl.append((i, s[0].lower(), s[1], s[2]))
names = {n.lower() for _, _, n, _ in decl}

# cadenas entre comillas en todo el codigo de scripts del pak (.c, @script, @cmd de los .txt)
quoted = set()
for n in ents:
    if n.endswith(('.c', '.c1', '.c2', '.txt', '.h')):
        t = get(data, ents, n) or ''
        for m in re.finditer(r'"([^"\n]{1,40})"', t):
            quoted.add(m.group(1).lower())
script_named = names & quoted

players = set()
for _, cmd, n, path in decl:
    t = get(data, ents, path) or ''
    m = re.search(r'^\s*type\s+(\w+)', t, re.M | re.I)
    if m and m.group(1).lower() == 'player':
        players.add(n.lower())

stay = players | script_named | keep
changed = 0
for i, cmd, n, path in decl:
    if cmd == 'load' and n.lower() not in stay:
        lines[i] = re.sub(r'^(\s*)load(\s)', r'\1know\2', lines[i], count=1, flags=re.I)
        changed += 1
open(out, 'w', encoding='latin-1', newline='').write('\r\n'.join(lines))
nload = sum(1 for _, c, _, _ in decl if c == 'load')
print(f"modelos: {len(decl)}  load originales: {nload}  pasan a know: {changed}  siguen en load: {nload - changed}")
print(f"  jugadores: {sorted(players)}")
if report:
    still = sorted(n for _, c, n, _ in decl if c == 'load' and n.lower() in stay)
    print("  siguen en load:", ' '.join(still))
