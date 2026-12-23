#!/usr/bin/env python3
"""Reescribe un .pak de OpenBOR sustituyendo o anadiendo ficheros.

Formato (packfile.c): 'PACK' + version (4 bytes) + datos de los ficheros; al final la
tabla de entradas {uint32 longitud_entrada, uint32 inicio, uint32 tamano, nombre\\0}
y como ultimos 4 bytes el desplazamiento de la tabla.

Uso:
  pakedit.py <entrada.pak> <salida.pak> [ruta/en/pak=fichero_local ...] [--del ruta ...]
  pakedit.py <entrada.pak> --extract ruta/en/pak <fichero_local>
Las rutas del pak no distinguen mayusculas ni '/' frente a '\\'.
"""
import struct, sys, os

def read_pak(path):
    with open(path, 'rb') as f:
        data = f.read()
    toff = struct.unpack_from('<I', data, len(data) - 4)[0]
    ents, p = [], toff
    while p + 12 <= len(data) - 4:
        ln, st, sz = struct.unpack_from('<III', data, p)
        if ln == 0:
            break
        name = data[p + 12:p + ln].split(b'\0')[0].decode('latin-1')
        ents.append([name, st, sz])
        p += ln
    return data, ents

def key(n):
    return n.replace('\\', '/').lower()

def main():
    a = sys.argv[1:]
    if len(a) >= 4 and a[1] == '--extract':
        data, ents = read_pak(a[0])
        for n, st, sz in ents:
            if key(n) == key(a[2]):
                open(a[3], 'wb').write(data[st:st + sz]); print('extraido', n, sz); return
        sys.exit('no existe en el pak: ' + a[2])
    src, dst, ops = a[0], a[1], a[2:]
    data, ents = read_pak(src)
    repl, dels, i = {}, set(), 0
    while i < len(ops):
        if ops[i] == '--del':
            dels.add(key(ops[i + 1])); i += 2; continue
        k, v = ops[i].split('=', 1)
        repl[key(k)] = (k, open(v, 'rb').read()); i += 1
    out = bytearray(data[:8])            # 'PACK' + version
    table = bytearray()
    seen = set()
    def add(name, blob):
        st = len(out); out.extend(blob)
        nb = name.encode('latin-1') + b'\0'
        ln = 12 + len(nb)
        table.extend(struct.pack('<III', ln, st, len(blob)) + nb)
    for n, st, sz in ents:
        k = key(n)
        if k in dels: continue
        if k in repl:
            add(n, repl[k][1]); seen.add(k); print('reemplazado', n)
        else:
            add(n, data[st:st + sz])
    for k, (orig, blob) in repl.items():
        if k not in seen:
            add(orig.replace('\\', '/'), blob); print('anadido', orig)
    toff = len(out)
    out.extend(table)
    out.extend(struct.pack('<I', toff))
    open(dst, 'wb').write(out)
    print('escrito', dst, len(out), 'bytes,', len(ents) - len(dels), 'entradas')

if __name__ == '__main__':
    main()
