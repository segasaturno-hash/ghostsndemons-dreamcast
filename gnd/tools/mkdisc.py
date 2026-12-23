#!/usr/bin/env python3
"""Escribe el disco de Dreamcast a partir del BOR.PAK ya convertido.

  mkdisc.py gdi <BOR.PAK> <carpeta dreamcast> <carpeta de salida>   -> disc.gdi + 3 pistas (GDEMU, emuladores)
  mkdisc.py cdi <BOR.PAK> <carpeta dreamcast> <fichero .cdi>        -> imagen para grabar en CD-R

<carpeta dreamcast>: 1ST_READ.BIN (GD-ROM), 1ST_READ_CDI.BIN (codificado para CD-R), IP_GDI.BIN, IP_CDI.BIN.

CD-R: el lector de la Dreamcast lee mejor y mas rapido la parte exterior del disco, asi que delante de los datos
se pone un fichero de relleno (0.0) y el juego queda al final. No se llena el CD entero: se dejan --libre MB
(por defecto 16) sin usar al borde, que es la zona que peor graban y leen muchos discos.

El CDI se escribe aqui mismo (formato DiscJuggler audio+datos, el mismo que hace cdi4dc de SiZiOUS, byte a byte).
La pagina web usa de este fichero solo la disposicion del disco (plan_iso, pista1, texto_gdi, relleno_cdi, pie_cdi)
y escribe los sectores en JavaScript (disco.js), que hace lo mismo que escribe_cdi().
"""
import sys, os, struct, time, argparse

S = 2048
CD_SECTORES = 332844          # CD-R de 74 minutos / 650 MB: asi cabe tambien en los de 80 / 700
LBA_CDI = 11702               # donde empieza la pista de datos en un CDI de audio+datos
LBA_GDI = 45000               # zona de alta densidad de un GD-ROM
VOLUMEN = 'GND'
FECHA = None                  # (anno, mes, dia, hora, min, seg); None = ahora
NOMBRE_CDI = 'disc.cdi'       # nombre que se guarda dentro de la cabecera del CDI


def fecha():
    return tuple(FECHA) if FECHA else tuple(time.localtime()[:6])


def both32(v):
    return struct.pack('<I', v) + struct.pack('>I', v)


def both16(v):
    return struct.pack('<H', v) + struct.pack('>H', v)


def txt(s, n):
    return s.encode('ascii')[:n].ljust(n, b' ')


def rec(name, lba, size, is_dir):
    """entrada de directorio ISO9660; name en bytes (b'\\0' = '.', b'\\1' = '..')"""
    t = fecha()
    n = len(name)
    r = bytearray(33 + n + (1 - n % 2))
    r[0] = len(r)
    r[2:10] = both32(lba)
    r[10:18] = both32(size)
    r[18:25] = bytes([t[0] - 1900, t[1], t[2], t[3], t[4], t[5], 0])
    r[25] = 2 if is_dir else 0
    r[28:32] = both16(1)
    r[32] = n
    r[33:33 + n] = name
    return bytes(r)


def plan_iso(ip, ents, base, volid=VOLUMEN, relleno=0):
    """Disposicion de la ISO. ip: bytes del IP.BIN; ents: [(NOMBRE.EXT, bytes)] en la raiz; relleno: sectores del
    fichero 0.0, que va FISICAMENTE el primero. Devuelve (cabecera de 21 sectores, [(nombre, bytes)] en el orden
    en que van en el disco, cada uno desde sector entero, sectores totales). El relleno sale con nombre None."""
    ents = [(n.upper(), sz) for n, sz in ents]
    if relleno:
        ents.append(('0.0', relleno * S))
    # 0-15 sistema, 16 PVD, 17 fin, 18 tabla L, 19 tabla M, 20 raiz, despues los ficheros
    cur = 21
    lba = {}
    fis = sorted(ents, key=lambda e: (e[0] != '0.0', e[0] != '1ST_READ.BIN', e[0]))   # relleno, 1ST_READ, resto
    for n, sz in fis:
        lba[n] = cur
        cur += (sz + S - 1) // S
    total = cur
    root = rec(b'\0', base + 20, S, True) + rec(b'\1', base + 20, S, True)
    for n, sz in sorted(ents):
        root += rec((n + ';1').encode('ascii'), base + lba[n], sz, False)
    if len(root) > S:
        raise SystemExit('demasiados ficheros para la raiz')
    pvd = bytearray(S)
    pvd[0] = 1; pvd[1:6] = b'CD001'; pvd[6] = 1
    pvd[8:40] = txt('SEGA SEGAKATANA', 32); pvd[40:72] = txt(volid, 32)
    pvd[80:88] = both32(base + total)
    pvd[120:124] = both16(1); pvd[124:128] = both16(1); pvd[128:132] = both16(S)
    pvd[132:140] = both32(10)
    pvd[140:144] = struct.pack('<I', base + 18)
    pvd[148:152] = struct.pack('>I', base + 19)
    pvd[156:190] = rec(b'\0', base + 20, S, True)
    for o, n in ((190, 128), (318, 128), (446, 128), (702, 37), (739, 37), (776, 37)):
        pvd[o:o + n] = b' ' * n
    pvd[574:702] = txt("GHOSTS'N DEMONS DREAMCAST - OPENBOR", 128)
    f = ('%04d%02d%02d%02d%02d%02d00' % fecha()).encode()
    pvd[813:829] = f; pvd[830:846] = f
    pvd[847:863] = b'0' * 16; pvd[864:880] = b'0' * 16
    pvd[881] = 1
    term = bytearray(S); term[0] = 255; term[1:6] = b'CD001'; term[6] = 1
    ptl = bytearray(S); ptl[0] = 1; ptl[2:6] = struct.pack('<I', base + 20); ptl[6:8] = struct.pack('<H', 1)
    ptm = bytearray(S); ptm[0] = 1; ptm[2:6] = struct.pack('>I', base + 20); ptm[6:8] = struct.pack('>H', 1)
    cab = bytes(ip[:16 * S]).ljust(16 * S, b'\0') + bytes(pvd) + bytes(term) + bytes(ptl) + bytes(ptm) + root.ljust(S, b'\0')
    return cab, [(None if n == '0.0' else n, sz) for n, sz in fis], total


LEEME = b"Ghosts'n Demons - Dreamcast (OpenBOR)\r\n"


def pista1():
    """pista 1 del GDI: una ISO minima con un LEEME, 300 sectores"""
    cab, fis, total = plan_iso(b'', [('LEEME.TXT', len(LEEME))], 0)
    return (cab + LEEME).ljust(300 * S, b'\0')


def texto_gdi():
    return '3\n1 0 4 2048 track01.iso 0\n2 450 0 2352 track02.raw 0\n3 45000 4 2048 track03.iso 0\n'


def relleno_cdi(tams, libre_mb):
    """sectores de relleno para que los datos acaben a libre_mb MB del borde de un CD de 74 minutos"""
    usados = 21 + sum((t + S - 1) // S for t in tams)
    return CD_SECTORES - libre_mb * 1024 * 1024 // S - LBA_CDI - usados


def sectores_iso(ip, files, base, relleno=0):
    """(generador de trozos de la ISO, multiplos de 2048; sectores totales). files: [(NOMBRE, ruta)]"""
    rutas = {n.upper(): p for n, p in files}
    cab, fis, total = plan_iso(ip, [(n, os.path.getsize(p)) for n, p in files], base, VOLUMEN, relleno)

    def gen():
        yield cab
        cero = bytes(S * 512)
        for n, sz in fis:
            if n is None:
                left = sz
                while left:
                    k = min(left, len(cero)); yield cero[:k]; left -= k
                continue
            with open(rutas[n], 'rb') as fi:
                while True:
                    b = fi.read(S * 512)
                    if not b:
                        break
                    if len(b) % S:
                        b += bytes(S - len(b) % S)
                    yield b
    return gen(), total


def gdi(pak, dc, out):
    os.makedirs(out, exist_ok=True)
    g, total = sectores_iso(open(os.path.join(dc, 'IP_GDI.BIN'), 'rb').read(),
                            [('1ST_READ.BIN', os.path.join(dc, '1ST_READ.BIN')), ('BOR.PAK', pak)], LBA_GDI)
    with open(os.path.join(out, 'track03.iso'), 'wb') as fo:
        for b in g:
            fo.write(b)
    open(os.path.join(out, 'track01.iso'), 'wb').write(pista1())
    open(os.path.join(out, 'track02.raw'), 'wb').write(bytes(300 * 2352))
    open(os.path.join(out, 'disc.gdi'), 'w', newline='\n').write(texto_gdi())
    print('GDI en', out)


# ---------------------------------------------------------------------------------------------------------------
# CDI (DiscJuggler), imagen audio + datos como la de cdi4dc 0.5b
# ---------------------------------------------------------------------------------------------------------------
def _tablas():
    f, b, e = [0] * 256, [0] * 256, [0] * 256
    for i in range(256):
        j = ((i << 1) ^ (0x11D if i & 0x80 else 0)) & 0xFF
        f[i] = j
        b[i ^ j] = i
        c = i
        for _ in range(8):
            c = (c >> 1) ^ (0xD8018001 if c & 1 else 0)
        e[i] = c
    return f, b, e


ECC_F, ECC_B, EDC_T = _tablas()


def _ecc(w, mayor, menor, mult, inc, dest):
    tam = mayor * menor
    for m in range(mayor):
        idx = (m >> 1) * mult + (m & 1)
        a = b = 0
        for _ in range(menor):
            t = w[idx]
            idx += inc
            if idx >= tam:
                idx -= tam
            a ^= t
            b ^= t
            a = ECC_F[a]
        a = ECC_B[ECC_F[a] ^ b]
        w[dest + m] = a
        w[dest + m + mayor] = a ^ b


def sector_m2f1(datos):
    """2048 bytes -> 2328: datos + EDC + paridad P + paridad Q de un sector modo 2 forma 1 (subcabecera a cero)"""
    w = bytearray(2340)                # 4 cabecera (a cero para la paridad) + 8 subcabecera + 2048 + 4 + 172 + 104
    w[12:2060] = datos
    c = 0
    for x in w[4:2060]:
        c = EDC_T[(c ^ x) & 0xFF] ^ (c >> 8)
    w[2060:2064] = struct.pack('<I', c)
    _ecc(w, 86, 24, 2, 86, 2064)
    _ecc(w, 52, 43, 86, 88, 2236)
    return bytes(w[12:])


def _tabla(tam, pares):
    b = bytearray(tam)
    for o, v in pares:
        b[o] = v
    return bytes(b)


def _trozos(tam, trozos):
    b = bytearray(tam)
    for o, h in trozos:
        b[o:o + len(h) // 2] = bytes.fromhex(h)
    return bytes(b)


GAP1 = _tabla(2336, ((2, 0x20), (6, 0x20), (0x91c, 0x3f), (0x91d, 0x13), (0x91e, 0xb0), (0x91f, 0xbe)))
GAP2 = _trozos(2336, (
    (0x008, '54444901500102020280ffffff'), (0x808, '7862216d'), (0x818, '937885f560f5f7f7f70baaaaaa'),
    (0x85e, '88a663b7'), (0x86e, 'c73cccf430f4f5f5f58b555555'), (0x8b4, 'f0c442da'), (0x8c6, '63b7d0f75926ea66'),
    (0x8d0, 'd100f3154df5f8317e2f6bcc4180e0f22340'), (0x8fa, '42dacb22935a1aa2'),
    (0x904, '7b000cbf10ab05b2e9afdccf4e0d6ecf7704')))
MARCA = bytes((0, 0, 1, 0, 0, 0, 255, 255, 255, 255))
CAB_SIG = _tabla(31, ((0x0b, 2), (0x16, 0x80), (0x17, 0x40), (0x18, 0x7e), (0x19, 0x05), (0x1d, 0x98)))
_COMUN = ((0x5a, 255), (0x5b, 255), (0x5c, 255), (0x5d, 255), (0x5e, 255), (0x5f, 255), (0x60, 255), (0x61, 255), (0x62, 1),
          (0x66, 0x80), (0x6a, 2), (0x6e, 0x10), (0x72, 0x44), (0x73, 0xac), (0xa0, 255), (0xa1, 255), (0xa2, 255), (0xa3, 255))
PISTA_AUDIO = _tabla(195, ((0, 2), (2, 0x96), (6, 0x2e), (7, 1), (0x24, 0xc4), (0x25, 1), (0x38, 2), (0x41, 0xc4), (0x42, 1),
                           (0xbd, 1)) + _COMUN)
PISTA_DATOS = _tabla(195, ((0, 2), (2, 0x96), (6, 0x9c), (7, 4), (0x10, 2), (0x18, 1), (0x20, 0xb6), (0x21, 0x2d), (0x38, 1),
                           (0x3c, 4), (0xb0, 2), (0xb8, 0xb6), (0xb9, 0x2d)) + _COMUN)
CAB_FIN = _tabla(42, ((1, 1), (5, 1), (0x26, 6), (0x29, 0x80)))
CDI_INICIO = 352800 + 710304      # ceros: cabecera + pista de audio en silencio


def cabeza_cdi():
    """lo que va delante de los sectores de datos, sin los ceros del principio (CDI_INICIO)"""
    return GAP1 * 75 + GAP2 * 75 + bytes(8)


def pie_cdi(sectores, nombre=None, volumen=VOLUMEN):
    """lo que va detras del ultimo sector de datos (sectores = los de la ISO, 300 como minimo): dos sectores de
    separacion y la cabecera del CDI, que va al final del fichero. Los 8 ultimos bytes del ultimo sector se pisan,
    por eso esta funcion se escribe 8 bytes antes del final de los datos."""
    nombre = (nombre or NOMBRE_CDI).encode('ascii')
    n = sectores + 2                                # asi cuenta cdi4dc los bloques de datos
    ini = MARCA * 2 + struct.pack('<HHB', 0x00AB, 0x0210, len(nombre)) + nombre + CAB_SIG
    d = bytearray(PISTA_DATOS)
    d[6:10] = struct.pack('<I', n & 0xFFFFFF)
    d[0x24:0x28] = struct.pack('<I', (n + 150) & 0xFFFFFF)
    d[0x41:0x45] = struct.pack('<I', (n + 150) & 0xFFFFFF)
    vol = txt(volumen, 32)
    pie = struct.pack('<HHI', 2, 1, 0) + ini + PISTA_AUDIO + ini + bytes(d) + ini
    pie += struct.pack('<IB', 301 + 11702 + (n - 1) - 150, len(vol)) + vol + CAB_FIN
    return GAP1 * 2 + pie + struct.pack('<I', len(pie) + 4)


def escribe_cdi(fo, trozos):
    """trozos: iterable de bytes multiplos de 2048 (la ISO con LBA 11702, de 300 sectores o mas)"""
    fo.write(bytes(CDI_INICIO))
    fo.write(cabeza_cdi())
    cero = sector_m2f1(bytes(S)) + bytes(8)
    nulo = bytes(S)
    n = 0
    for b in trozos:
        out = bytearray()
        for i in range(0, len(b), S):
            d = b[i:i + S]
            out += cero if d == nulo else sector_m2f1(d) + bytes(8)
        fo.write(out)
        n += len(b) // S
    fo.seek(fo.tell() - 8)
    fo.write(pie_cdi(n))


def cdi(pak, dc, out, libre_mb, sin_relleno):
    datos = [('1ST_READ.BIN', os.path.join(dc, '1ST_READ_CDI.BIN')), ('BOR.PAK', pak)]
    relleno = 0 if sin_relleno else relleno_cdi([os.path.getsize(p) for _, p in datos], libre_mb)
    if relleno < 0:
        raise SystemExit('el juego no cabe en un CD de 74 minutos dejando %d MB libres' % libre_mb)
    g, total = sectores_iso(open(os.path.join(dc, 'IP_CDI.BIN'), 'rb').read(), datos, LBA_CDI, relleno)
    print('datos %d MB + relleno %d MB; el disco se ocupa hasta %d de %d MB (libres %d MB)' % (
        (total - relleno) * S >> 20, relleno * S >> 20, (LBA_CDI + total) * S >> 20, CD_SECTORES * S >> 20,
        (CD_SECTORES - LBA_CDI - total) * S >> 20))
    with open(out, 'wb') as fo:
        escribe_cdi(fo, g)
    print('CDI en', out, '(%d MB)' % (os.path.getsize(out) >> 20))


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('formato', choices=('gdi', 'cdi')); ap.add_argument('pak'); ap.add_argument('dc'); ap.add_argument('salida')
    ap.add_argument('--libre', type=int, default=10)
    ap.add_argument('--sin-relleno', action='store_true')
    ap.add_argument('--fecha', help='AAAAMMDDhhmmss, para repetir una imagen byte a byte')
    a = ap.parse_args()
    if a.fecha:
        f = a.fecha
        FECHA = (int(f[0:4]), int(f[4:6]), int(f[6:8]), int(f[8:10]), int(f[10:12]), int(f[12:14]))
    if a.formato == 'gdi':
        gdi(a.pak, a.dc, a.salida)
    else:
        cdi(a.pak, a.dc, a.salida, a.libre, a.sin_relleno)
