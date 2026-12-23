"""Lectura y escritura de paks de OpenBOR (indice al final)."""
import struct


def read_pak(path):
    data = open(path, 'rb').read()
    toff = struct.unpack_from('<I', data, len(data) - 4)[0]
    ents, p = [], toff
    while p + 12 <= len(data) - 4:
        ln, st, sz = struct.unpack_from('<III', data, p)
        if ln == 0:
            break
        name = data[p + 12:p + ln].split(b'\0')[0]
        ents.append((name, st, sz))
        p += ln
    return data, ents, toff


def key(n):
    if isinstance(n, bytes):
        n = n.decode('latin-1')
    return n.replace('\\', '/').lower()


class Pak:
    def __init__(self, path):
        self.data, self.ents, self.toff = read_pak(path)
        self.by = {key(e[0]): e for e in self.ents}

    def get(self, name):
        e = self.by.get(key(name))
        if not e:
            return None
        return self.data[e[1]:e[1] + e[2]]

    def has(self, name):
        return key(name) in self.by


def append_files(src_path, dst_path, files):
    """copia el pak anadiendo (o sustituyendo) ficheros: files = [(nombre con '/', bytes)]"""
    data, ents, toff = read_pak(src_path)
    newnames = {key(n) for n, _ in files}
    out = bytearray(data[:toff])
    table = bytearray()
    for name, st, sz in ents:
        if key(name) in newnames:
            continue
        rec = struct.pack('<II', st, sz) + name + b'\0'
        table += struct.pack('<I', len(rec) + 4) + rec
    for name, blob in files:
        while len(out) % 4:
            out += b'\0'
        pos = len(out)
        out += blob
        rec = struct.pack('<II', pos, len(blob)) + name.replace('/', '\\').encode('latin-1') + b'\0'
        table += struct.pack('<I', len(rec) + 4) + rec
    t = len(out)
    out += table + struct.pack('<I', t)
    open(dst_path, 'wb').write(out)
