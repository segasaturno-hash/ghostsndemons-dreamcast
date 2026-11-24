#!/usr/bin/env python3
"""Prototipo de ruta grafica nativa de Dreamcast: sprites preparados en PC en el formato FINAL del PVR.
La consola solo los lee, los sube a VRAM y los dibuja; no convierte ni reordena pixeles.

Formatos (uno por ejecucion, mismos fotogramas para comparar):
  0 ARGB1555 no entrelazada (referencia: lo que hoy genera la consola en el primer dibujado)
  1 PAL4 entrelazada (15 colores + transparente; si no caben, error)
  2 PAL8 entrelazada
  3 VQ (ARGB1555) entrelazada: una pagina cuadrada con todos los fotogramas y un codebook de 2 KB
--mitad: el arte esta dibujado a doble tamano (cada pixel logico = bloque 2x2); se guarda a la mitad
         y el PVR lo dibuja a x2 (se informa de los pixeles que no cumplen el 2x2).

Cada imagen -> '<imagen>.dct':
  '<4sBBHHHHhhHHIHH': 'DCT2', formato(|0x10 mitad), banco, w, h, tw, th, clipl, clipt, srcw, srch,
                      bytes, u0, v0 (posicion en la pagina VQ)
  u16 colores[256] por indice ORIGINAL con la paleta de dibujo (0x7FFF = indice que no se usa)
  u16 paleta hardware[256] (PAL4: 16 entradas; PAL8: 256)
  datos
VQ: 'data/dcprep/page0.dcv': 'DCV1', u16 N, u16 0, u32 bytes, codebook (256 x 4 texeles) + indices (N/2)^2
'data/dcprep.txt': "<modo> <formato> <mitad> <filtro>", "pal <imagen o ->", y la lista de imagenes.
  modo 0 solo ruta antigua, 1 subida en el primer dibujado, 2 subida al cargar; filtro 0 bilineal, 1 punto

Uso: preptex.py <pak entrada> <pak salida> --modo M --formato F [--mitad] [--punto] [--paleta img] imagenes..."""
import sys, os, struct, io, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pakutil import Pak, append_files
from PIL import Image

NOUSE = 0x7FFF


def pow2(v, m=8):
    p = m
    while p < v:
        p <<= 1
    return p


def c1555(r, g, b):
    return 0x8000 | ((r & 0xF8) << 7) | ((g & 0xF8) << 2) | (b >> 3)


def morton(x, y):
    v = 0
    for i in range(11):
        v |= ((y >> i) & 1) << (2 * i) | ((x >> i) & 1) << (2 * i + 1)
    return v


def twidx(x, y, w, h):
    """indice entrelazado del PVR (y en los bits pares); rectangulos = cuadrados seguidos"""
    if w > h:
        return (x // h) * h * h + morton(x % h, y)
    if h > w:
        return (y // w) * w * w + morton(x, y % w)
    return morton(x, y)


def pal16_of(blob):
    im = Image.open(io.BytesIO(blob))
    pal = (im.getpalette() or []) + [0] * 768
    p = [c1555(pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2]) for i in range(256)]
    p[0] = 0
    return p


def load(blob, name, drawpal, half):
    im = Image.open(io.BytesIO(blob))
    if im.mode != 'P':
        raise SystemExit('%s: no es de paleta (%s)' % (name, im.mode))
    W, H = im.size
    px = im.tobytes()
    p16 = drawpal or pal16_of(blob)
    rows = [y for y in range(H) if any(px[y * W:(y + 1) * W])]
    t, b = rows[0], rows[-1]
    cols = [x for x in range(W) if any(px[y * W + x] for y in range(t, b + 1))]
    l, r = cols[0], cols[-1]
    w, h = r - l + 1, b - t + 1
    idx = [[px[(t + y) * W + l + x] for x in range(w)] for y in range(h)]
    used = {i for row in idx for i in row if i}
    colors = [p16[i] if i in used else NOUSE for i in range(256)]
    colors[0] = 0
    d = dict(name=name, W=W, H=H, l=l, t=t, w=w, h=h, idx=idx, col=colors, lost=0)
    if half:
        # muestra la esquina del bloque 2x2 en coordenadas de la imagen original
        ox, oy = l & 1, t & 1
        hw, hh = (w + ox + 1) // 2, (h + oy + 1) // 2
        hidx = [[0] * hw for _ in range(hh)]
        for yy in range(hh):
            for xx in range(hw):
                sx, sy = xx * 2 - ox, yy * 2 - oy
                hidx[yy][xx] = idx[sy][sx] if 0 <= sx < w and 0 <= sy < h else 0
        for y in range(h):
            for x in range(w):
                if idx[y][x] != hidx[(y + oy) // 2][(x + ox) // 2]:
                    d['lost'] += 1
        if ox or oy:
            print('aviso: %s recorte impar (%d,%d): la mitad se desplaza' % (name, l, t))
        d['idx'], d['w'], d['h'] = hidx, hw, hh
    return d


def vq_encode(blocks, k=256, iters=12):
    """k-medias sobre bloques 2x2 (vectores a,r,g,b de 4 texeles); si hay <= k distintos es exacto"""
    def vec(bl):
        v = []
        for c in bl:
            v += [((c >> 15) & 1) * 255, ((c >> 10) & 31) * 8, ((c >> 5) & 31) * 8, (c & 31) * 8]
        return v
    uniq = {}
    for bl in blocks:
        uniq[bl] = uniq.get(bl, 0) + 1
    keys = list(uniq)
    if len(keys) <= k:
        return keys, {bl: i for i, bl in enumerate(keys)}, len(keys)
    vecs = {bl: vec(bl) for bl in keys}
    cent = [vecs[bl] for bl in sorted(keys, key=lambda b: -uniq[b])[:k]]
    asg = {}
    for _ in range(iters):
        sums = [[0] * 16 for _ in range(k)]
        cnt = [0] * k
        for bl in keys:
            v = vecs[bl]
            best, bd = 0, 1 << 60
            for ci, c in enumerate(cent):
                dd = 0
                for a, b2 in zip(v, c):
                    dd += (a - b2) * (a - b2)
                    if dd >= bd:
                        break
                if dd < bd:
                    bd, best = dd, ci
            asg[bl] = best
            n = uniq[bl]
            cnt[best] += n
            s = sums[best]
            for i2 in range(16):
                s[i2] += v[i2] * n
        for ci in range(k):
            if cnt[ci]:
                cent[ci] = [s / cnt[ci] for s in sums[ci]]
    book = []
    for c in cent:
        tex = []
        for i2 in range(4):
            a, r, g, b = c[i2 * 4:i2 * 4 + 4]
            tex.append(0 if a < 128 else
                       0x8000 | (min(31, int(r / 8 + .5)) << 10) | (min(31, int(g / 8 + .5)) << 5) | min(31, int(b / 8 + .5)))
        book.append(tuple(tex))
    return book, asg, len(keys)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('src'); ap.add_argument('dst')
    ap.add_argument('--modo', type=int, default=2)
    ap.add_argument('--formato', type=int, default=0)
    ap.add_argument('--mitad', action='store_true')
    ap.add_argument('--punto', action='store_true')
    ap.add_argument('--paleta')
    ap.add_argument('imgs', nargs='+')
    a = ap.parse_args()
    fmt, half = a.formato, a.mitad
    pak = Pak(a.src)
    drawpal = pal16_of(pak.get(a.paleta)) if a.paleta else None
    imgs = [load(pak.get(n), n, drawpal, half) for n in a.imgs]
    cfg = '%d %d %d %d\npal %s\n%s\n' % (a.modo, fmt, int(half), int(a.punto), a.paleta or '-', '\n'.join(a.imgs))
    files = [('data/dcprep.txt', cfg.encode())]
    bank = 3                                    # banco de paleta reservado a sprites en el prototipo
    # paleta hardware unificada por color (PAL4/PAL8)
    hwcols = []
    for im in imgs:
        for i in range(1, 256):
            c = im['col'][i]
            if c != NOUSE and c not in hwcols:
                hwcols.append(c)
    if fmt == 1 and len(hwcols) > 15:
        raise SystemExit('PAL4 no cabe: %d colores + transparente' % len(hwcols))
    if fmt == 2 and len(hwcols) > 255:
        raise SystemExit('PAL8 no cabe: %d colores' % len(hwcols))
    hwpal = [0] + hwcols + [0] * (255 - len(hwcols))
    print('colores visibles distintos: %d' % len(hwcols))
    total, page = 0, None
    if fmt == 3:
        N = 32
        while True:
            x = y = sh = 0
            pos, ok = [], True
            for im in sorted(imgs, key=lambda i: -i['h']):
                w2, h2 = (im['w'] + 1) & ~1, (im['h'] + 1) & ~1
                if x + w2 > N:
                    x, y, sh = 0, y + sh, 0
                if y + h2 > N or w2 > N:
                    ok = False
                    break
                pos.append((im, x, y))
                x += w2
                sh = max(sh, h2)
            if ok:
                break
            N *= 2
        tex = [[0] * N for _ in range(N)]
        for im, px0, py0 in pos:
            im['u0'], im['v0'] = px0, py0
            for yy in range(im['h']):
                for xx in range(im['w']):
                    i = im['idx'][yy][xx]
                    tex[py0 + yy][px0 + xx] = im['col'][i] if i else 0
        nb = N // 2
        blocks = [(tex[by * 2][bx * 2], tex[by * 2 + 1][bx * 2], tex[by * 2][bx * 2 + 1], tex[by * 2 + 1][bx * 2 + 1])
                  for by in range(nb) for bx in range(nb)]
        book, asg, nuniq = vq_encode(blocks)
        book = list(book) + [(0, 0, 0, 0)] * (256 - len(book))
        data = bytearray(2048 + nb * nb)
        for ci, bl in enumerate(book):
            struct.pack_into('<4H', data, ci * 8, *bl)
        bad = alpha_bad = 0
        for by in range(nb):
            for bx in range(nb):
                bl = blocks[by * nb + bx]
                ci = asg[bl]
                data[2048 + morton(bx, by)] = ci
                for p0, p1 in zip(bl, book[ci]):
                    if p0 != p1:
                        bad += 1
                        alpha_bad += (p0 >> 15) != (p1 >> 15)
        files.append(('data/dcprep/page0.dcv', b'DCV1' + struct.pack('<HHI', N, 0, len(data)) + bytes(data)))
        total, page = len(data), N
        vis = sum(1 for im in imgs for row in im['idx'] for i in row if i)
        print('VQ: pagina %dx%d, %d bloques 2x2 distintos, texeles alterados %d (de ellos transparencia %d) de %d visibles; %d bytes'
              % (N, N, nuniq, bad, alpha_bad, vis, len(data)))
    for im in imgs:
        w, h = im['w'], im['h']
        if fmt == 0:
            tw, th = max(16, pow2(w)), pow2(h)
            out = bytearray(tw * h * 2)
            for y in range(h):
                for x in range(w):
                    i = im['idx'][y][x]
                    if i:
                        struct.pack_into('<H', out, (y * tw + x) * 2, im['col'][i])
            vram = tw * th * 2
        elif fmt in (1, 2):
            tw, th = pow2(w), pow2(h)
            out = bytearray(tw * th if fmt == 2 else tw * th // 2)
            for y in range(h):
                for x in range(w):
                    i = im['idx'][y][x]
                    v = 1 + hwcols.index(im['col'][i]) if i else 0
                    n = twidx(x, y, tw, th)
                    if fmt == 2:
                        out[n] = v
                    else:
                        out[n >> 1] |= v << (4 * (n & 1))
            vram = len(out)
        else:
            tw = th = page
            out, vram = b'', 0
        total += vram
        hdr = struct.pack('<4sBBHHHHhhHHIHH', b'DCT2', fmt | (0x10 if half else 0), bank, w, h, tw, th,
                          im['l'], im['t'], im['W'], im['H'], len(out), im.get('u0', 0), im.get('v0', 0))
        files.append((im['name'] + '.dct', hdr + struct.pack('<256H', *im['col']) + struct.pack('<256H', *hwpal) + bytes(out)))
        print('%-28s %3dx%-3d -> %4dx%-4d %6d bytes%s' % (im['name'], w, h, tw, th, len(out),
                                                       ('  (%d px no siguen el 2x2)' % im['lost']) if im['lost'] else ''))
    print('formato %d%s: VRAM pedida %d bytes (antes del redondeo de KOS)' % (fmt, ' mitad' if half else '', total))
    append_files(a.src, a.dst, files)
    print('-> %s' % a.dst)


if __name__ == '__main__':
    main()
