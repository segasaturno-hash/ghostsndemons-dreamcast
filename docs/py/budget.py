#!/usr/bin/env python3
"""Presupuesto de sprites nativos del PVR para un nivel (todo en PC, sin tocar la consola).

1. Modelos posibles del nivel: spawns y nombres del .txt del nivel, modelos 'load' de models.txt, jugadores,
   y cierre transitivo por nombres de modelo citados en los .txt de los modelos y en sus scripts (#import/#include).
2. Por fotograma: recorte, 2x exacto (reconstruccion sin diferencias) -> mitad; si no, tamano completo.
   Indices usados -> PAL4 si caben en 15 + transparente; si no, PAL8.
3. VRAM: texturas sueltas (potencia de 2 + reserva de KOS) frente a paginas compartidas (estanterias con 1 px
   de separacion), y VQ en paginas (2 KB de codebook + 1 byte por bloque 2x2; exacto si <= 256 bloques).
4. Paletas: grupos PAL4 de <= 15 indices por modelo x variantes de paleta (palette, alternatepal, remap);
   PAL8: 256 entradas por variante. Capacidad: 1024 entradas, menos las que usan los fondos.
5. RAM: copia RLE que conserva hoy el motor (formato exacto de encodesprite) y datos preparados.

Uso: budget.py <pak> <nivel.txt> [--log consola.txt] [--pagina 256] [--json salida.json]"""
import sys, os, io, re, struct, json, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pakutil import Pak, key
from PIL import Image

IMGCMDS = {'frame', 'icon', 'iconpain', 'icondie', 'iconget', 'iconw', 'iconmphigh', 'iconmphalf', 'iconmplow',
           'iconspecial', 'parrow', 'parrow2', 'parrow3', 'parrow4', 'mask'}
KOS_OVER = 32           # medido: cada pvr_mem_malloc reserva ~32 bytes mas (redondeo/cabecera)


def pow2(v, m=8):
    p = m
    while p < v:
        p <<= 1
    return p


def rle_size(rows, w):
    """bytes de s_sprite como encodesprite (sin paleta: los fotogramas usan la del modelo)"""
    n = 0
    for r in rows:
        x = 0
        while True:
            x0 = x
            while x < w and x - x0 < 0xFE and not r[x]:
                x += 1
            if x >= w:
                n += 1
                break
            n += 1
            if not r[x]:
                n += 1
                continue
            x0 = x
            while x < w and x - x0 < 0xFF and r[x]:
                x += 1
            n += 1 + (x - x0)
    return 13 * 4 + 4 * len(rows) + n        # cabecera s_sprite (13 int) + tabla de filas + datos


class Pages:
    """estanterias en paginas cuadradas de lado S; devuelve bytes de VRAM con el formato dado"""
    def __init__(self, S, bpp_num, bpp_den, gap=1):
        self.S, self.num, self.den, self.gap = S, bpp_num, bpp_den, gap
        self.items = []

    def add(self, w, h):
        self.items.append((w, h))

    def pack(self):
        S, g = self.S, self.gap
        pages = []          # (usado_alto, estanterias)
        cur = None
        x = y = sh = 0
        for w, h in sorted(self.items, key=lambda t: -t[1]):
            w2, h2 = w + g, h + g
            if w2 > S or h2 > S:
                pages.append(('grande', pow2(w), pow2(h)))   # textura propia
                continue
            if cur is None:
                cur = [0]
                x = y = sh = 0
            if x + w2 > S:
                x, y, sh = 0, y + sh, 0
            if y + h2 > S:
                pages.append(('pagina', S, S))
                cur = [0]
                x = y = sh = 0
            x += w2
            sh = max(sh, h2)
            cur[0] = y + sh
        if cur is not None:
            # la ultima pagina se recorta a la menor altura potencia de 2 que cabe (rectangular)
            pages.append(('pagina', S, max(8, pow2(cur[0]))))
        tot = 0
        for _, w, h in pages:
            tot += (w * h * self.num) // self.den + KOS_OVER
        return tot, len(pages)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('pak'); ap.add_argument('level')
    ap.add_argument('--log'); ap.add_argument('--pagina', type=int, default=256)
    ap.add_argument('--json')
    ap.add_argument('--incluir-log', action='store_true')
    ap.add_argument('--ventana', type=int, default=960, help='ancho (px de nivel) de lo que puede coincidir')
    ap.add_argument('--vram-libre', type=int, default=5841, help='KB libres tras pvr_init (medido)')
    ap.add_argument('--fondos-kb', type=int, default=0, help='KB de VRAM de las capas del nivel (medido)')
    a = ap.parse_args()
    pak = Pak(a.pak)

    def text(p):
        b = pak.get(p)
        return b.decode('latin-1').replace('\r', '') if b else ''

    models, mtype = {}, {}
    for l in text('data/models.txt').split('\n'):
        t = l.split('#')[0].split()
        if len(t) >= 3 and t[0].lower() in ('load', 'know'):
            models[t[1].lower()] = key(t[2])
            mtype[t[1].lower()] = t[0].lower()
    names = set(models)
    word = re.compile(r'[A-Za-z0-9_\-]+')

    def resolve_img(f):
        k = key(f)
        if pak.has(k):
            return k
        for ext in ('.gif', '.png', '.pcx', '.bmp'):
            if pak.has(k + ext):
                return k + ext
        return None

    script_cache = {}

    def script_refs(path, seen):
        """nombres de modelo citados en un script y sus #import/#include"""
        path = key(path)
        if path in seen or not pak.has(path):
            return set()
        seen.add(path)
        if path in script_cache:
            return script_cache[path]
        s = text(path)
        out = set()
        for lit in re.findall(r'"([^"\n]{1,40})"', s):
            if lit.lower() in names:
                out.add(lit.lower())
        for inc in re.findall(r'#\s*(?:import|include)\s+"([^"]+)"', s):
            out |= script_refs(inc, seen)
        script_cache[path] = out
        return out

    info = {}

    def scan_model(m):
        if m in info:
            return info[m]
        path = models[m]
        s = text(path)
        d = dict(name=m, path=path, imgs=[], pal=None, variants=[], remaps=0, nopal=False, deps=set(), player=False,
                 globalmap=False)
        first_img = None
        for l in s.split('\n'):
            t = l.split('#')[0].split()
            if not t:
                continue
            c = t[0].lower()
            if c == 'type' and len(t) > 1 and t[1].lower() == 'player':
                d['player'] = True
            if c == 'globalmap' and len(t) > 1 and t[1] != '0':
                d['globalmap'] = True
            if c == 'palette' and len(t) > 1:
                if t[1].lower() == 'none':
                    d['nopal'] = True
                elif not d['pal']:
                    d['pal'] = resolve_img(t[1])
            elif c == 'alternatepal' and len(t) > 1:
                r = resolve_img(t[1])
                if r:
                    d['variants'].append(r)
                    first_img = first_img or r
            elif c == 'remap':
                d['remaps'] += 1
            elif c in IMGCMDS and len(t) > 1:
                r = resolve_img(t[1])
                if r and r not in d['imgs']:
                    d['imgs'].append(r)
                    if c == 'frame':
                        first_img = first_img or r
            elif c.endswith('script') and len(t) > 1:
                d['deps'] |= script_refs(t[1], set())
            for w in t[1:]:
                if w.lower() in names and w.lower() != m:
                    d['deps'].add(w.lower())
        if not d['pal'] and not d['nopal']:
            d['pal'] = first_img
        d['deps'].discard(m)
        info[m] = d
        return d

    # semillas
    lvl = text(key(a.level))
    seeds = set()
    for w in word.findall(lvl):
        if w.lower() in names:
            seeds.add(w.lower())
    for lit in re.findall(r'([A-Za-z0-9_/\\.]+\.c)\b', lvl):
        seeds |= script_refs(lit, set())
    startup = {m for m in models if mtype[m] == 'load'}
    players = {m for m in models if scan_model(m)['player']}
    todo = list(seeds | startup | players)
    allm = set()
    while todo:
        m = todo.pop()
        if m in allm:
            continue
        allm.add(m)
        for dpd in scan_model(m)['deps']:
            if dpd not in allm:
                todo.append(dpd)

    # modelos cargados de verdad segun una consola (comprobacion); con --incluir-log se suman al conjunto
    seen_log = set()
    if a.log and os.path.exists(a.log):
        for l in open(a.log, encoding='latin-1', errors='replace'):
            mm = re.match(r"Loading '([^']+)'", l.strip())
            if mm:
                seen_log.add(mm.group(1).lower())
    missed = sorted((seen_log - allm) & names)
    if a.incluir_log:
        todo = list(seen_log & names)
        while todo:
            m = todo.pop()
            if m in allm:
                continue
            allm.add(m)
            todo += [x for x in scan_model(m)['deps'] if x not in allm]

    # apariciones del nivel por posicion (para lo que coincide en pantalla)
    spawns = []
    cur = None
    for l in lvl.split('\n'):
        t = l.split('#')[0].split()
        if not t:
            continue
        c = t[0].lower()
        if c == 'spawn' and len(t) > 1:
            cur = [t[1].lower(), None, []]
        elif c in ('item', '2pitem', '3pitem', '4pitem', 'weapon') and cur and len(t) > 1:
            cur[2].append(t[1].lower())
        elif c == 'at' and cur and len(t) > 1:
            try:
                cur[1] = int(float(t[1]))
            except ValueError:
                cur[1] = 0
            spawns.append(cur)
            cur = None

    def closure(ms):
        out, todo2 = set(), list(ms)
        while todo2:
            m = todo2.pop()
            if m in out or m not in names:
                continue
            out.add(m)
            todo2 += list(scan_model(m)['deps'])
        return out

    # paletas
    palcache = {}

    def pal16(img):
        if img in palcache:
            return palcache[img]
        im = Image.open(io.BytesIO(pak.get(img)))
        p = (im.getpalette() or []) + [0] * 768
        r = [0x8000 | ((p[i*3] & 0xF8) << 7) | ((p[i*3+1] & 0xF8) << 2) | (p[i*3+2] >> 3) for i in range(256)]
        r[0] = 0
        palcache[img] = r
        return r

    # fotogramas (una imagen puede estar en varios modelos: se cuenta una vez, en el primero)
    frames = {}
    for m in sorted(allm):
        for img in scan_model(m)['imgs']:
            if img in frames:
                continue
            im = Image.open(io.BytesIO(pak.get(img)))
            if im.mode != 'P':
                frames[img] = None
                continue
            W, H = im.size
            px = im.tobytes()
            rows = [px[y * W:(y + 1) * W] for y in range(H)]
            ys = [y for y in range(H) if any(rows[y])]
            if not ys:
                frames[img] = dict(empty=True, model=m)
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
            # 2x exacto en coordenadas de la imagen original (reconstruccion sin diferencias)
            exact = True
            ox, oy = l & 1, t & 1
            for yy in range(h):
                sy = yy + oy
                src = crop[yy - (sy & 1)] if yy - (sy & 1) >= 0 else None
                row = crop[yy]
                for xx in range(w):
                    sx = xx + ox
                    bx = xx - (sx & 1)
                    v = src[bx] if (src is not None and bx >= 0) else 0
                    if row[xx] != v:
                        exact = False
                        break
                if not exact:
                    break
            frames[img] = dict(model=m, w=w, h=h, exact=exact, used=used, rle=rle_size(crop, w),
                               hw=(w + ox + 1) // 2, hh=(h + oy + 1) // 2)

    # paginas y texturas sueltas
    S = a.pagina
    p4 = Pages(S, 1, 2); p8 = Pages(S, 1, 1); pa = Pages(S, 2, 1); vq = []
    p4full = Pages(S, 1, 2)
    loose = dict(pal4=0, pal8=0, argb_now=0)
    nfr = nexact = npal4 = npal8 = 0
    rle_total = 0
    per_model = []
    vq_pages = {}
    for m in sorted(allm):
        d = scan_model(m)
        mf = [frames[i] for i in d['imgs'] if frames.get(i) and not frames[i].get('empty') and frames[i]['model'] == m]
        if not mf:
            continue
        mv = dict(name=m, frames=len(mf), exact=0, pal4=0, pal8=0, rle=0, vram_now=0, maxcol=0, variants=1 + len(d['variants']) + d['remaps'])
        for f in mf:
            nfr += 1
            w, h = (f['hw'], f['hh']) if f['exact'] else (f['w'], f['h'])
            nexact += f['exact']
            mv['exact'] += f['exact']
            mv['rle'] += f['rle']
            rle_total += f['rle']
            mv['maxcol'] = max(mv['maxcol'], len(f['used']))
            now = max(16, pow2(f['w'])) * pow2(f['h']) * 2       # ruta actual: ARGB1555 completo
            mv['vram_now'] += now
            loose['argb_now'] += now + KOS_OVER
            if len(f['used']) <= 15:
                npal4 += 1; mv['pal4'] += 1
                loose['pal4'] += pow2(w) * pow2(h) // 2 + KOS_OVER
                p4.add(w, h)
            else:
                npal8 += 1; mv['pal8'] += 1
                loose['pal4'] += pow2(w) * pow2(h) + KOS_OVER    # (va en PAL8)
                p8.add(w, h)
            p4full.add(f['w'], f['h'])
            pa.add(w, h)
            vq_pages.setdefault(m, []).append(f)
        # grupos PAL4 del modelo: indices usados agrupados en conjuntos de <= 15
        groups = []
        for f in sorted(mf, key=lambda f: -len(f['used'])):
            if len(f['used']) > 15:
                continue
            for g in groups:
                if len(g | f['used']) <= 15:
                    g |= f['used']
                    break
            else:
                groups.append(set(f['used']))
        mv['groups4'] = len(groups)
        mv['banks4'] = len(groups) * mv['variants']
        mv['pal8_variants'] = mv['variants'] if mv['pal8'] else 0
        per_model.append(mv)

    # VQ por paginas del modelo (ARGB1555 de 2 bits/texel; exactitud = bloques distintos <= 256 por pagina)
    vq_bytes = vq_pages_n = vq_lossy = 0
    vq_detail = []
    for m, fl in vq_pages.items():
        tot_area = sum(((f['hw'] if f['exact'] else f['w']) + 1 & ~1) * ((f['hh'] if f['exact'] else f['h']) + 1 & ~1) for f in fl)
        # estimacion de paginas: area con 75 % de ocupacion
        n = max(1, -(-int(tot_area / 0.75) // (S * S)))
        vq_pages_n += n
        vq_bytes += n * (2048 + (S // 2) * (S // 2) + KOS_OVER)
    tot4, n4 = p4.pack(); tot8, n8 = p8.pack(); tota, na = pa.pack(); tot4f, n4f = p4full.pack()

    # salida
    print('== presupuesto de sprites para %s' % a.level)
    print('modelos posibles: %d (arranque %d, del nivel %d, jugadores %d, el resto por dependencias)' %
          (len(allm), len(startup & allm), len(seeds), len(players)))
    if seen_log:
        print('comprobacion con la consola: %d modelos cargados de verdad; no previstos por el analisis: %d %s%s' %
              (len(seen_log), len(missed), ', '.join(missed),
               ' (sumados al conjunto)' if a.incluir_log else ''))
    print('fotogramas: %d (2x exactos -> mitad: %d; completos: %d); PAL4 posible: %d, PAL8: %d' %
          (nfr, nexact, nfr - nexact, npal4, npal8))
    print()
    print('VRAM de sprites (KB, con relleno potencia de 2, separacion de 1 px y ~32 B por reserva de KOS):')
    print('  ruta actual si todo estuviera residente (ARGB1555 completo, sueltas): %7d' % (loose['argb_now'] // 1024))
    print('  PAL4/PAL8 seleccion por fotograma, texturas sueltas:                %7d' % (loose['pal4'] // 1024))
    print('  PAL4/PAL8 seleccion por fotograma, paginas %dx%d:                   %7d  (%d paginas PAL4, %d PAL8)' %
          (S, S, (tot4 + tot8) // 1024, n4, n8))
    print('  ARGB1555 (sin paleta) con mitad, paginas:                           %7d  (%d paginas)' % (tota // 1024, na))
    print('  PAL4 sin usar la mitad, paginas (para comparar):                     %7d' % (tot4f // 1024))
    print('  VQ por paginas del modelo (estimado, 75%% de ocupacion):             %7d  (%d paginas)' % (vq_bytes // 1024, vq_pages_n))
    print()
    banks4 = sum(mv['banks4'] for mv in per_model)
    pal8v = sum(mv['pal8_variants'] for mv in per_model)
    print('Paletas (si todos los modelos posibles estuvieran a la vez):')
    print('  bancos PAL4 de 16 = %d (%d entradas); bancos PAL8 de 256 = %d (%d entradas)' % (banks4, banks4 * 16, pal8v, pal8v * 256))
    print('  capacidad: 1024 entradas; los fondos de este nivel usan 1 banco de 256 en el registro actual')
    print()
    # lo que puede coincidir: jugadores + arranque + apariciones dentro de una ventana, con dependencias
    pm = {mv['name']: mv for mv in per_model}
    always = closure(players | (startup & allm))
    worst = None
    xs = sorted({s[1] for s in spawns})
    for x0 in xs:
        win = {s[0] for s in spawns if x0 <= s[1] < x0 + a.ventana} | {i for s in spawns if x0 <= s[1] < x0 + a.ventana for i in s[2]}
        ms = closure(win) | always
        b4 = sum(pm[m]['groups4'] for m in ms if m in pm)
        b8 = sum(1 for m in ms if m in pm and pm[m]['pal8'])
        if worst is None or b4 * 16 + b8 * 256 > worst[0]:
            worst = (b4 * 16 + b8 * 256, x0, b4, b8, len(ms), sorted(win))
    print('Paletas a la vez (peor ventana de %d px, una variante por modelo):' % a.ventana)
    if worst:
        print('  en x=%d: %d modelos (con jugadores, arranque y dependencias); bancos PAL4 %d, modelos con PAL8 %d -> %d entradas'
              % (worst[1], worst[4], worst[2], worst[3], worst[0]))
        print('  apariciones de esa ventana: %s' % ' '.join(worst[5]))
    print()
    tot_pal = tot4 + tot8
    print('VRAM que debe coexistir (KB): libre tras pvr_init %d; pantalla 512x512 ARGB 512; contador 32; fondos del nivel %d; '
          'cache antigua de sprites (hoy) 1024' % (a.vram_libre, a.fondos_kb))
    print('  queda para sprites nativos: %d KB con la cache antigua, %d KB si la cache baja a 256 KB; '
          'necesario PAL4/PAL8 en paginas: %d KB' %
          (a.vram_libre - 512 - 32 - a.fondos_kb - 1024, a.vram_libre - 512 - 32 - a.fondos_kb - 256, tot_pal // 1024))
    print()
    print('RAM: copia RLE que conserva hoy el motor para estos fotogramas: %d KB' % (rle_total // 1024))
    print('     datos preparados (solo de paso, se liberan al subir): %d KB en total; pico = la mayor pagina (%d KB)'
          % (tot_pal // 1024, S * S // 1024))
    print()
    print('por modelo (los mayores):')
    print('  modelo           fotog mitad PAL4 PAL8 maxcol variantes gruposPAL4 bancosPAL4  RLE KB  VRAM hoy KB')
    for mv in sorted(per_model, key=lambda v: -v['vram_now'])[:40]:
        print('  %-16s %5d %5d %4d %4d %6d %9d %10d %10d %7d %11d' % (mv['name'], mv['frames'], mv['exact'], mv['pal4'], mv['pal8'],
              mv['maxcol'], mv['variants'], mv['groups4'], mv['banks4'], mv['rle'] // 1024, mv['vram_now'] // 1024))
    if a.json:
        json.dump(dict(models=sorted(allm), per_model=per_model, seen_log=sorted(seen_log)), open(a.json, 'w'), indent=1, default=list)


if __name__ == '__main__':
    main()
