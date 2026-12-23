#!/usr/bin/env python3
"""Fase 1 de sprites nativos: todas las texturas de los modelos posibles de un nivel, preparadas en PC en
paginas PAL4/PAL8 entrelazadas (formato final del PVR), en un solo fichero 'data/dcspr.bin' que el motor
carga entero al arrancar y deja residente en VRAM.

Por fotograma: mitad si la reconstruccion a tamano completo es exacta (bloques 2x2 en coordenadas de la
imagen original), si no tamano completo. PAL4 si usa <= 15 indices; si no, PAL8 (indices originales).
PAL4: los fotogramas de cada modelo se agrupan (union de indices <= 15); la textura guarda el numero
local (1..15) y el grupo dice que indice original es cada uno. El banco de paleta lo pone el motor en
cada cuadro con la paleta EFECTIVA de dibujo (paleta del modelo, alternatepal, remap...).

Formato (little endian):
  'DCSP', u32 version=1, u32 npaginas, u32 nfotogramas, u32 ngrupos, u32 bytes_cadenas
  paginas:    u8 formato (1 PAL4, 2 PAL8), u8 0, u16 ancho, u16 alto, u16 0, u32 offset, u32 bytes (16 B)
  grupos:     u8 n, u8 indices[15]                                                        (16 B)
  fotogramas: u32 offset_nombre, u16 pagina, u16 x, u16 y, u16 w, u16 h, u8 formato, u8 mitad,
              u16 grupo, s16 clipl, s16 clipt, u16 wcompleto, u16 hcompleto               (28 B)
  cadenas (nombres en minusculas con '/', terminados en 0), relleno a 32, datos de las paginas (alineados a 32)

Uso: dcsprpak.py <pak entrada> <pak salida> <json de budget.py> [--pagina 256] [--antigua]
  --antigua: escribe data/dcnative.txt = 0 (motor por la ruta antigua, para comparar)"""
import sys, os, io, json, struct, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pakutil import Pak, append_files, key
from PIL import Image

IMGCMDS = {'frame', 'icon', 'iconpain', 'icondie', 'iconget', 'iconw', 'iconmphigh', 'iconmphalf', 'iconmplow',
           'iconspecial', 'parrow', 'parrow2', 'parrow3', 'parrow4'}


def morton(x, y):
    v = 0
    for i in range(11):
        v |= ((y >> i) & 1) << (2 * i) | ((x >> i) & 1) << (2 * i + 1)
    return v


def pow2(v, m=8):
    p = m
    while p < v:
        p <<= 1
    return p


def twidx(x, y, w, h):
    if w > h:
        return (x // h) * h * h + morton(x % h, y)
    if h > w:
        return (y // w) * w * w + morton(x, y % w)
    return morton(x, y)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('src'); ap.add_argument('dst'); ap.add_argument('json')
    ap.add_argument('--pagina', type=int, default=256)
    ap.add_argument('--antigua', action='store_true')
    a = ap.parse_args()
    S = a.pagina
    pak = Pak(a.src)
    models = {}
    for l in pak.get('data/models.txt').decode('latin-1').replace('\r', '').split('\n'):
        t = l.split('#')[0].split()
        if len(t) >= 3 and t[0].lower() in ('load', 'know'):
            models[t[1].lower()] = key(t[2])
    want = json.load(open(a.json))['models']

    def resolve(f):
        k = key(f)
        if pak.has(k):
            return k
        for ext in ('.gif', '.png', '.pcx', '.bmp'):
            if pak.has(k + ext):
                return k + ext
        return None

    # imagenes por modelo (una imagen va con el primer modelo que la usa)
    owner, order = {}, []
    for m in sorted(want):
        if m not in models:
            continue
        for l in pak.get(models[m]).decode('latin-1').replace('\r', '').split('\n'):
            t = l.split('#')[0].split()
            if len(t) > 1 and t[0].lower() in IMGCMDS:
                r = resolve(t[1])
                if r and r not in owner:
                    owner[r] = m
                    order.append(r)

    frames = []
    for img in order:
        im = Image.open(io.BytesIO(pak.get(img)))
        if im.mode != 'P':
            continue
        W, H = im.size
        px = im.tobytes()
        rows = [px[y * W:(y + 1) * W] for y in range(H)]
        ys = [y for y in range(H) if any(rows[y])]
        if not ys:
            continue
        t, b = ys[0], ys[-1]
        xs = [x for x in range(W) if any(rows[y][x] for y in range(t, b + 1))]
        l, r = xs[0], xs[-1]
        w, h = r - l + 1, b - t + 1
        crop = [rows[y][l:r + 1] for y in range(t, b + 1)]
        used = set()
        for row in crop:
            used.update(row)
        used.discard(0)
        ox, oy = l & 1, t & 1
        hw, hh = (w + ox + 1) // 2, (h + oy + 1) // 2
        half = [[0] * hw for _ in range(hh)]
        for yy in range(hh):
            for xx in range(hw):
                sx, sy = xx * 2 - ox, yy * 2 - oy
                half[yy][xx] = crop[sy][sx] if 0 <= sx < w and 0 <= sy < h else 0
        exact = all(crop[y][x] == half[(y + oy) // 2][(x + ox) // 2] for y in range(h) for x in range(w))
        pix = half if exact else [list(rw) for rw in crop]
        frames.append(dict(name=img, model=owner[img], l=l, t=t, W=w, H=h, half=exact, pix=pix,
                           w=len(pix[0]), h=len(pix), used=used, fmt=1 if len(used) <= 15 else 2))

    # grupos PAL4 por modelo
    groups = []
    bymodel = {}
    for f in frames:
        bymodel.setdefault(f['model'], []).append(f)
    for m, fl in bymodel.items():
        mg = []
        for f in sorted(fl, key=lambda f: -len(f['used'])):
            if f['fmt'] != 1:
                continue
            for gi in mg:
                if len(groups[gi] | f['used']) <= 15:
                    groups[gi] |= f['used']
                    f['group'] = gi
                    break
            else:
                groups.append(set(f['used']))
                mg.append(len(groups) - 1)
                f['group'] = len(groups) - 1
    glists = [sorted(g) for g in groups]

    # paginas por formato (estanterias, 1 px de separacion)
    pages = []
    for fmt in (1, 2):
        fl = sorted([f for f in frames if f['fmt'] == fmt], key=lambda f: (-f['h'], -f['w']))
        cur = None
        for f in fl:
            w2, h2 = f['w'] + 1, f['h'] + 1
            if w2 > S or h2 > S:
                # textura propia (rectangular, potencia de 2)
                pages.append(dict(fmt=fmt, W=pow2(f['w']), H=pow2(f['h']), items=[f]))
                f['page'], f['px'], f['py'] = len(pages) - 1, 0, 0
                continue
            if cur is None or (cur['x'] + w2 > S and cur['y'] + cur['sh'] + h2 > S) or \
               (cur['x'] + w2 <= S and cur['y'] + h2 > S):
                cur = dict(fmt=fmt, x=0, y=0, sh=0, items=[], W=S, H=S, idx=len(pages))
                pages.append(cur)
            if cur['x'] + w2 > S:
                cur['x'], cur['y'], cur['sh'] = 0, cur['y'] + cur['sh'], 0
            # OJO: el numero de pagina es el de 'cur', no el de la ultima pagina creada: una imagen ancha y baja
            # (textura propia) que cae en medio del orden anade su pagina detras, y los fotogramas siguientes de la
            # estanteria quedaban apuntando a ESA pagina (vacia en su posicion): salian invisibles (caballo de end1)
            f['page'], f['px'], f['py'] = cur['idx'], cur['x'], cur['y']
            cur['items'].append(f)
            cur['x'] += w2
            cur['sh'] = max(cur['sh'], h2)

    # la ultima pagina de cada formato se recorta a la menor altura potencia de 2 que cabe
    for pg in pages:
        if 'sh' in pg and pg is not None:
            pass
    for fmt in (1, 2):
        lst = [p for p in pages if p['fmt'] == fmt and 'sh' in p]
        if lst:
            p = lst[-1]
            p['H'] = max(8, pow2(p['y'] + p['sh']))
    datas = []
    for pg in pages:
        PW, PH = pg['W'], pg['H']
        if pg['fmt'] == 1:
            d = bytearray(PW * PH // 2)
        else:
            d = bytearray(PW * PH)
        for f in pg['items']:
            if pg['fmt'] == 1:
                lut = {ix: k + 1 for k, ix in enumerate(glists[f['group']])}
            for y in range(f['h']):
                row = f['pix'][y]
                for x in range(f['w']):
                    v = row[x]
                    if not v:
                        continue
                    n = twidx(f['px'] + x, f['py'] + y, PW, PH)
                    if pg['fmt'] == 1:
                        d[n >> 1] |= lut[v] << (4 * (n & 1))
                    else:
                        d[n] = v
        datas.append(bytes(d))

    strs = bytearray()
    soff = []
    for f in frames:
        soff.append(len(strs))
        strs += f['name'].encode('latin-1') + b'\0'
    hdr = b'DCSP' + struct.pack('<IIIII', 1, len(pages), len(frames), len(groups), len(strs))
    body = bytearray()
    pos0 = len(hdr) + 16 * len(pages) + 16 * len(groups) + 28 * len(frames) + len(strs)
    pos = (pos0 + 31) & ~31
    ptab = bytearray()
    for pg, d in zip(pages, datas):
        ptab += struct.pack('<BBHHHII', pg['fmt'], 0, pg['W'], pg['H'], 0, pos, len(d))
        pos += (len(d) + 31) & ~31
    gtab = bytearray()
    for g in glists:
        gtab += struct.pack('<B', len(g)) + bytes(g + [0] * (15 - len(g)))
    ftab = bytearray()
    for f, so in zip(frames, soff):
        ftab += struct.pack('<IHHHHHBBHhhHHH', so, f['page'], f['px'], f['py'], f['w'], f['h'], f['fmt'], int(f['half']),
                            f.get('group', 0xFFFF), f['l'], f['t'], f['W'], f['H'], 0)      # 28 bytes
    out = bytearray(hdr + ptab + gtab + ftab + strs)
    for d in datas:
        while len(out) % 32:
            out += b'\0'
        out += d
    n4 = sum(1 for p in pages if p['fmt'] == 1)
    n8 = len(pages) - n4
    b4 = sum(len(d) for p, d in zip(pages, datas) if p['fmt'] == 1)
    b8 = sum(len(d) for p, d in zip(pages, datas) if p['fmt'] == 2)
    print('modelos %d, fotogramas %d (mitad %d, PAL4 %d, PAL8 %d), grupos PAL4 %d' %
          (len(bymodel), len(frames), sum(f['half'] for f in frames), sum(f['fmt'] == 1 for f in frames),
           sum(f['fmt'] == 2 for f in frames), len(groups)))
    print('texturas: %d PAL4 (%d KB) + %d PAL8 (%d KB) = %d KB de VRAM (+32 B por reserva); fichero %d KB' %
          (n4, b4 // 1024, n8, b8 // 1024, (b4 + b8) // 1024, len(out) // 1024))
    for p, d in zip(pages, datas):
        if 'sh' not in p:
            print('  textura propia %s %dx%d %s (%d KB)' % ('PAL4' if p['fmt'] == 1 else 'PAL8', p['W'], p['H'],
                                                       p['items'][0]['name'], len(d) // 1024))
    files = [('data/dcspr.bin', bytes(out)), ('data/dcnative.txt', b'0\n' if a.antigua else b'1\n')]
    append_files(a.src, a.dst, files)
    print('->', a.dst)


if __name__ == '__main__':
    main()
