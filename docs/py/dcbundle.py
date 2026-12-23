#!/usr/bin/env python3
"""Reordena un .pak de OpenBOR para Dreamcast: los ficheros de cada modelo quedan SEGUIDOS (su .txt,
sprites, sonidos, scripts con sus #include) para que el motor los lea con una sola lectura grande.
Anade 'data/dcbundles.bin' con la tabla de paquetes: por cada modelo, inicio y tamano de su tramo.
El formato del pak no cambia (el motor sigue usando su indice).

Formato de dcbundles.bin: cabecera 'DCBN', uint32 n; n entradas de 40 bytes:
  char nombre[32] (minusculas, sin ruta), uint32 inicio, uint32 tamano.

Uso: dcbundle.py <entrada.pak> <salida.pak>"""
import sys, struct, re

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
    first = min(e[1] for e in ents) if ents else 8
    return data, ents, first

def key(n):
    return n.decode('latin-1').replace('\\', '/').lower()

def main():
    src, dst = sys.argv[1], sys.argv[2]
    data, ents, first = read_pak(src)
    byname = {}
    for e in ents:
        byname[key(e[0])] = e
    def blob(k):
        _, st, sz = byname[k]
        return data[st:st + sz]
    def resolve(tok):
        t = tok.strip('"\'').replace('\\', '/').lower()
        if t in byname:
            return t
        for ext in ('.png', '.gif', '.pcx', '.bmp', '.wav', '.c', '.txt'):
            if t + ext in byname:
                return t + ext
        return None
    def refs_of(k, seen):
        """ficheros que cita un txt o script (y los #include de los scripts), recursivo"""
        if k in seen:
            return []
        seen.add(k)
        out = [k]
        try:
            txt = blob(k).decode('latin-1')
        except Exception:
            return out
        for tok in re.findall(r'[A-Za-z0-9_./\\-]+\.(?:png|gif|pcx|bmp|wav|c|h)\b|data[/\\][A-Za-z0-9_./\\-]+', txt, re.I):
            r = resolve(tok)
            if r and r not in seen:
                if r.endswith(('.c', '.h', '.txt')) and not r.startswith('data/chars/') and r.endswith('.txt'):
                    continue            # no arrastrar otros modelos ni niveles
                if r.endswith('.txt'):
                    continue
                out += refs_of(r, seen) if r.endswith(('.c', '.h')) else [r]
                seen.add(r)
        return out

    # modelos de models.txt en orden
    models = []
    for l in blob('data/models.txt').decode('latin-1').replace('\r', '').split('\n'):
        t = l.split('#')[0].split()
        if len(t) >= 3 and t[0].lower() in ('load', 'know'):
            f = resolve(t[2])
            if f:
                models.append((t[1].lower(), f))

    placed = set()
    order = []
    bundles = []        # (nombre, primer indice en order, ultimo+1)
    for name, f in models:
        files = [x for x in refs_of(f, set()) if x not in placed]
        a = len(order)
        for x in files:
            placed.add(x)
            order.append(x)
        if len(order) > a:
            bundles.append((name, a, len(order)))
    rest = [key(e[0]) for e in ents if key(e[0]) not in placed and key(e[0]) != 'data/dcbundles.bin']
    order += rest

    out = bytearray(data[:first])
    table = bytearray()
    pos_of = {}
    for k in order:
        name, st, sz = byname[k]
        pos = len(out)
        pos_of[k] = (pos, sz)
        out += data[st:st + sz]
        rec = struct.pack('<II', pos, sz) + name + b'\0'
        table += struct.pack('<I', len(rec) + 4) + rec
    # tabla de paquetes
    bt = bytearray(b'DCBN' + struct.pack('<I', len(bundles)))
    sizes = []
    for name, a, b in bundles:
        s = pos_of[order[a]][0]
        e = pos_of[order[b - 1]][0] + pos_of[order[b - 1]][1]
        sizes.append((e - s, name))
        bt += name.encode('latin-1')[:31].ljust(32, b'\0') + struct.pack('<II', s, e - s)
    pos = len(out)
    out += bt
    rec = struct.pack('<II', pos, len(bt)) + b'data\\dcbundles.bin\0'
    table += struct.pack('<I', len(rec) + 4) + rec
    toff = len(out)
    out += table + struct.pack('<I', toff)
    open(dst, 'wb').write(out)
    sizes.sort(reverse=True)
    print('paquetes: %d modelos; %d ficheros agrupados de %d' % (len(bundles), len(placed), len(ents)))
    print('mayores (KB):', ', '.join('%s %d' % (n, s // 1024) for s, n in sizes[:12]))
    print('total agrupado: %d KB' % (sum(s for s, _ in sizes) // 1024))

if __name__ == '__main__':
    main()
