#!/usr/bin/env python3
"""Ghosts'n Demons -> Dreamcast: convierte el GND.PAK ORIGINAL del usuario en el BOR.PAK que lleva el disco.
Todo se hace en el ordenador del usuario; este programa no contiene ningun dato del juego.

Pasos:
  1. sonidos: WAV a mono/22050/8 bits cuando no se pierde nada (wavconv)
  2. models.txt: los modelos 'load' pasan a 'know' (se cargan al llegar a su fase) salvo Arthur
  3. ficheros de cada modelo seguidos, para leerlos de una vez del disco (dcbundle)
  4. efectos a ADPCM, el formato del chip de sonido (adpcmconv)
  5. paquetes de sprites por fase en el formato de la consola (budget + dcsprpak)
  6. pak final con los paquetes dentro

Uso: gnd2dc.py <GND.PAK original> <BOR.PAK salida> [--tmp carpeta] [--hilos N] [--enproceso]
  --enproceso: sin lanzar otros procesos (es como corre dentro del navegador); el resultado es el mismo.
Las herramientas (wavconv.py, dcbundle.py, adpcmconv.py, budget.py, dcsprpak.py, pakedit.py, pakutil.py) van en la misma carpeta."""
import sys, os, re, io, hashlib, subprocess, tempfile, shutil, time, argparse, importlib, contextlib
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)
from pakutil import Pak, append_files

# version del juego con la que se ha hecho y probado el port
CONOCIDOS = {'ef6139a439bf0d11cf0dc6d05d676af7': "Ghosts'n Demons v1.8.0"}
# fases con paquete de sprites propio (dcspr.bin, el que se carga al arrancar, es el de st1)
NIVELES = ('end1 end1b end2 end3 end4 end5 intr intr2 rnk rnk0 rnk2 rnk3 st1 st1h st2 st2boss st2h st2sel1 st2sel2 '
           'st3a st3b st3bh st4a st4b st4boss st5 st5h st6 st6h st7 st7boss st7boss2 st7h').split()
SIGUEN_EN_LOAD = {'arthur'}
ENPROCESO = False


class Aviso(Exception):
    pass


def run(tool, *args):
    """ejecuta una herramienta con esos argumentos: en otro proceso o, con ENPROCESO, llamando a su main()"""
    if not ENPROCESO:
        r = subprocess.run([sys.executable, '-I', os.path.join(HERE, tool)] + list(args), capture_output=True, text=True)
        if r.returncode != 0:
            raise Aviso('ERROR en %s:\n%s\n%s' % (tool, r.stdout[-2000:], r.stderr[-2000:]))
        return r.stdout
    mod = importlib.import_module(tool[:-3])
    old, buf = sys.argv, io.StringIO()
    sys.argv = [tool] + list(args)
    try:
        with contextlib.redirect_stdout(buf):
            mod.main()
    except SystemExit as e:
        if e.code not in (None, 0):
            raise Aviso('ERROR en %s: %s\n%s' % (tool, e.code, buf.getvalue()[-2000:]))
    finally:
        sys.argv = old
    return buf.getvalue()


def models_know(texto):
    out = []
    for l in texto.split('\n'):
        s = l.split('#')[0].split()
        if len(s) >= 3 and s[0].lower() == 'load' and s[1].lower() not in SIGUEN_EN_LOAD:
            l = re.sub(r'^(\s*)load(\s)', r'\1know\2', l, count=1, flags=re.I)
        out.append(l)
    return '\n'.join(out)


def md5_fichero(path):
    h = hashlib.md5()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    return h.hexdigest()


def convertir(entrada, salida, tmp, hilos=1, forzar=False, log=print, progreso=None):
    """progreso(paso 1..6, hechos, total): avisos para la barra de la pagina"""
    def paso(n, txt, k=0, tot=0):
        log('[%d/6] %s' % (n, txt))
        if progreso:
            progreso(n, k, tot)
    md5 = md5_fichero(entrada)
    if md5 in CONOCIDOS:
        log('Juego reconocido: %s' % CONOCIDOS[md5])
    elif not forzar:
        raise Aviso('Este GND.PAK no es la version probada (%s). md5: %s' % (', '.join(CONOCIDOS.values()), md5))
    else:
        log('AVISO: version no probada (md5 %s); se intenta de todas formas' % md5)
    T = lambda n: os.path.join(tmp, n)

    def borra(*ns):
        for n in ns:
            if os.path.exists(T(n)):
                os.remove(T(n))
    paso(1, 'sonidos'); run('wavconv.py', entrada, T('snd.pak'))
    paso(2, 'lista de modelos')
    txt = Pak(T('snd.pak')).get('data/models.txt').decode('latin-1')
    open(T('models.txt'), 'wb').write(models_know(txt).encode('latin-1'))
    run('pakedit.py', T('snd.pak'), T('mod.pak'), 'data/models.txt=' + T('models.txt'))
    borra('snd.pak', 'models.txt')
    paso(3, 'agrupar ficheros de cada modelo'); run('dcbundle.py', T('mod.pak'), T('bun.pak'))
    borra('mod.pak')
    paso(4, 'efectos a ADPCM'); run('adpcmconv.py', T('bun.pak'), T('adpcm.pak'))
    paso(5, 'sprites de %d fases (es el paso largo)' % len(NIVELES), 0, len(NIVELES))
    hechos = [0]

    def nivel(L):
        run('budget.py', T('bun.pak'), 'data/levels/%s.txt' % L, '--json', T('lv_%s.json' % L))
        run('dcsprpak.py', T('bun.pak'), T('spr_%s.pak' % L), T('lv_%s.json' % L))
        b = Pak(T('spr_%s.pak' % L)).get('data/dcspr.bin')
        borra('spr_%s.pak' % L, 'lv_%s.json' % L)
        hechos[0] += 1
        log('      %2d/%d %s' % (hechos[0], len(NIVELES), L))
        if progreso:
            progreso(5, hechos[0], len(NIVELES))
        return L, b
    if ENPROCESO or hilos <= 1:
        packs = dict(nivel(L) for L in NIVELES)
    else:
        with ThreadPoolExecutor(hilos) as ex:
            packs = dict(ex.map(nivel, NIVELES))
    borra('bun.pak')
    paso(6, 'pak final')
    files = []
    for L in sorted(NIVELES, key=lambda x: 'dcspr_%s.bin' % x):
        files.append(('data/dcspr_%s.bin' % L, packs[L]))
        if L == 'st1':
            files.append(('data/dcspr.bin', packs[L]))
    files.append(('data/dcnative.txt', b'1\n'))
    append_files(T('adpcm.pak'), salida, files)
    borra('adpcm.pak')


def main():
    global ENPROCESO
    ap = argparse.ArgumentParser()
    ap.add_argument('entrada'); ap.add_argument('salida')
    ap.add_argument('--tmp'); ap.add_argument('--hilos', type=int, default=max(1, (os.cpu_count() or 2) - 1))
    ap.add_argument('--forzar', action='store_true', help='seguir aunque el pak no sea la version probada')
    ap.add_argument('--enproceso', action='store_true')
    a = ap.parse_args()
    ENPROCESO = a.enproceso
    t0 = time.time()
    tmp = a.tmp or tempfile.mkdtemp(prefix='gnd2dc_')
    os.makedirs(tmp, exist_ok=True)
    try:
        convertir(a.entrada, a.salida, tmp, a.hilos, a.forzar, log=lambda s: print(s, flush=True))
    except Aviso as e:
        sys.exit(str(e))
    finally:
        if not a.tmp:
            shutil.rmtree(tmp, ignore_errors=True)
    print('Hecho: %s (%d KB) en %d s' % (a.salida, os.path.getsize(a.salida) // 1024, time.time() - t0))


if __name__ == '__main__':
    main()
