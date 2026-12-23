/* Ghosts'n Demons -> Dreamcast: todo el trabajo pesado, fuera del hilo de la pagina.
   Carga Python (Pyodide) + Pillow, mete dentro las herramientas de py/ y el juego del usuario (el ZIP que se
   descarga de la pagina de su autor, o el GND.PAK suelto), lo convierte y escribe el disco (GDI o CDI).
   Nada sale del ordenador: no hay ninguna subida.

   Mensajes que recibe:  {type:'convertir', file|url, forzar}   {type:'disco', formato:'gdi'|'cdi', libre, fecha, md5}
                         {type:'ack'} (la pagina ya ha guardado el trozo anterior)
   Mensajes que envia:   log, progreso {fase, k, tot}, convertido, open {name, size}, write {buf}, close {md5},
                         hecho {info}, error {text, codigo} */
const PYODIDE = 'https://cdn.jsdelivr.net/pyodide/v0.27.7/full/';
const HERRAMIENTAS = ['gnd2dc.py', 'mkdisc.py', 'wavconv.py', 'dcbundle.py', 'adpcmconv.py', 'budget.py', 'dcsprpak.py', 'pakedit.py', 'pakutil.py'];
const S = 2048, TROZO = 512;                       // sectores por trozo (1 MB)
let py = null, espera = null;
const post = (m, tr) => self.postMessage(m, tr || []);
const log = (s) => post({ type: 'log', text: String(s) });

async function baja(ruta) {
  const r = await fetch(ruta, { cache: 'no-cache' });
  if (!r.ok) throw new Error('no se pudo cargar ' + ruta);
  return new Uint8Array(await r.arrayBuffer());
}

async function prepara() {
  if (py) return;
  post({ type: 'progreso', fase: 'python', k: 0, tot: 1 });
  importScripts(PYODIDE + 'pyodide.js');
  py = await loadPyodide({ indexURL: PYODIDE });
  await py.loadPackage('pillow');
  for (const d of ['/py', '/in', '/out', '/w', '/dc']) py.FS.mkdirTree(d);
  for (const n of HERRAMIENTAS) py.FS.writeFile('/py/' + n, await baja('py/' + n));
  py.runPython("import sys; sys.path.insert(0, '/py')");
}

async function convertir(m) {
  await prepara();
  post({ type: 'progreso', fase: 'leer', k: 0, tot: 1 });
  const buf = m.file ? await m.file.arrayBuffer() : await (await fetch(m.url)).arrayBuffer();
  if (m.pakhecho) {                                 // solo pruebas: un BOR.PAK ya convertido
    py.FS.writeFile('/out/BOR.PAK', new Uint8Array(buf));
    return post({ type: 'convertido', bytes: buf.byteLength });
  }
  py.FS.writeFile('/in/entrada', new Uint8Array(buf));
  py.globals.set('js_log', log);
  py.globals.set('js_prog', (paso, k, tot) => post({ type: 'progreso', fase: 'paso' + paso, k, tot }));
  py.globals.set('forzar', !!m.forzar);
  const t0 = performance.now();
  await py.runPythonAsync(`
import gnd2dc, os, zipfile, shutil
gnd2dc.ENPROCESO = True
fallo = ''
try:
    if zipfile.is_zipfile('/in/entrada'):
        # el ZIP del juego: dentro esta Paks/GND.PAK
        with zipfile.ZipFile('/in/entrada') as z:
            paks = [i for i in z.infolist() if i.filename.lower().endswith('.pak')]
            gnd = [i for i in paks if os.path.basename(i.filename).lower() == 'gnd.pak'] or paks
            if not gnd:
                raise gnd2dc.Aviso('NOPAK')
            i = max(gnd, key=lambda x: x.file_size)
            js_log('En el ZIP: %s (%d MB)' % (i.filename, i.file_size >> 20))
            with z.open(i) as fi, open('/in/GND.PAK', 'wb') as fo:
                shutil.copyfileobj(fi, fo, 1 << 20)
        os.remove('/in/entrada')
    else:
        os.rename('/in/entrada', '/in/GND.PAK')
    gnd2dc.convertir('/in/GND.PAK', '/out/BOR.PAK', '/w', 1, forzar, log=js_log, progreso=js_prog)
except gnd2dc.Aviso as e:
    fallo = str(e)
finally:
    for f in ('/in/entrada', '/in/GND.PAK'):
        if os.path.exists(f):
            os.remove(f)
`);
  const fallo = py.globals.get('fallo');
  if (fallo) {
    const e = new Error(fallo);
    e.codigo = fallo === 'NOPAK' ? 'nopak' : fallo.indexOf('md5') >= 0 ? 'version' : 'otro';
    throw e;
  }
  post({ type: 'convertido', bytes: py.FS.stat('/out/BOR.PAK').size, segundos: Math.round((performance.now() - t0) / 1000) });
}

/* ---------- sectores de CD modo 2 forma 1: datos + EDC + paridad P y Q (lo mismo que mkdisc.sector_m2f1) ---------- */
const ECC_F = new Uint8Array(256), ECC_B = new Uint8Array(256), EDC_T = new Uint32Array(256);
for (let i = 0; i < 256; i++) {
  const j = ((i << 1) ^ (i & 0x80 ? 0x11D : 0)) & 0xFF;
  ECC_F[i] = j; ECC_B[i ^ j] = i;
  let c = i;
  for (let k = 0; k < 8; k++) c = (c >>> 1) ^ (c & 1 ? 0xD8018001 : 0);
  EDC_T[i] = c >>> 0;
}
const W = new Uint8Array(2340);                    // 4 cabecera a cero + 8 subcabecera + 2048 + 4 EDC + 172 P + 104 Q
function ecc(mayor, menor, mult, inc, dest) {
  const tam = mayor * menor;
  for (let m = 0; m < mayor; m++) {
    let idx = (m >> 1) * mult + (m & 1), a = 0, b = 0;
    for (let n = 0; n < menor; n++) {
      const t = W[idx];
      idx += inc; if (idx >= tam) idx -= tam;
      a ^= t; b ^= t; a = ECC_F[a];
    }
    a = ECC_B[ECC_F[a] ^ b];
    W[dest + m] = a; W[dest + m + mayor] = a ^ b;
  }
}
/* src[so..so+2048) -> out[oo..oo+2328); los 8 bytes siguientes de out se dejan a cero */
function sector(src, so, out, oo) {
  W.set(src.subarray(so, so + S), 12);
  let c = 0;
  for (let i = 4; i < 2060; i++) c = EDC_T[(c ^ W[i]) & 0xFF] ^ (c >>> 8);
  W[2060] = c & 255; W[2061] = (c >>> 8) & 255; W[2062] = (c >>> 16) & 255; W[2063] = (c >>> 24) & 255;
  ecc(86, 24, 2, 86, 2064);
  ecc(52, 43, 86, 88, 2236);
  out.set(W.subarray(12), oo);
}
let SECTOR_CERO = null;
function esCero(b, o) {
  for (let i = o, f = o + S; i < f; i++) if (b[i]) return false;
  return true;
}

/* ---------- la ISO, a trozos: cabecera (de Python), relleno, 1ST_READ.BIN, BOR.PAK ---------- */
function* trozosIso(cab, fis, primero) {
  yield { b: cab, cero: false };
  for (const [nombre, tam] of fis) {
    const sect = Math.ceil(tam / S);
    if (nombre === null) {                          // relleno: ceros
      for (let s = 0; s < sect; s += TROZO) yield { b: new Uint8Array(Math.min(TROZO, sect - s) * S), cero: true };
    } else if (nombre === '1ST_READ.BIN') {
      const b = new Uint8Array(sect * S); b.set(primero); yield { b, cero: false };
    } else {
      const f = py.FS.open('/out/' + nombre, 'r');
      try {
        for (let s = 0; s < sect; s += TROZO) {
          const b = new Uint8Array(Math.min(TROZO, sect - s) * S);
          py.FS.read(f, b, 0, Math.min(b.length, tam - s * S), s * S);
          yield { b, cero: false };
        }
      } finally { py.FS.close(f); }
    }
  }
}

function* trozosCdi(iso, total, inicio, cabeza, pie) {
  if (!SECTOR_CERO) { SECTOR_CERO = new Uint8Array(2336); sector(new Uint8Array(S), 0, SECTOR_CERO, 0); }
  for (let o = 0; o < inicio; o += 1 << 20) yield new Uint8Array(Math.min(1 << 20, inicio - o));
  yield cabeza;
  let hechos = 0;
  for (const { b, cero } of iso) {
    const n = b.length / S;
    let out = new Uint8Array(n * 2336);
    for (let i = 0; i < n; i++) {
      if (cero || esCero(b, i * S)) out.set(SECTOR_CERO, i * 2336); else sector(b, i * S, out, i * 2336);
    }
    hechos += n;
    if (hechos === total) out = out.subarray(0, out.length - 8);     // el pie pisa los 8 ultimos bytes
    yield out;
  }
  yield pie;
}

async function emite(name, size, trozos, conMd5, avance) {
  post({ type: 'open', name, size });
  if (conMd5) py.runPython('import hashlib\n_h = hashlib.md5()');
  const upd = conMd5 ? py.runPython('lambda b: _h.update(b.to_bytes())') : null;
  let n = 0;
  for (let b of trozos) {
    if (b.byteOffset !== 0 || b.byteLength !== b.buffer.byteLength) b = b.slice();   // para poder transferirlo
    if (upd) upd(b);
    n += b.length;
    const ok = new Promise((r) => { espera = r; });
    post({ type: 'write', buf: b }, [b.buffer]);
    await ok;
    if (avance) avance(n);
  }
  if (n !== size) throw new Error(name + ': han salido ' + n + ' bytes y se esperaban ' + size);
  post({ type: 'close', name, md5: conMd5 ? py.runPython('_h.hexdigest()') : null });
}

async function disco(m) {
  const cdi = m.formato === 'cdi';
  const primero = await baja(cdi ? 'dc/1ST_READ_CDI.BIN' : 'dc/1ST_READ.BIN');
  py.FS.writeFile('/dc/IP.BIN', await baja(cdi ? 'dc/IP_CDI.BIN' : 'dc/IP_GDI.BIN'));
  const d = new Date();
  const fecha = m.fecha || [d.getFullYear(), d.getMonth() + 1, d.getDate(), d.getHours(), d.getMinutes(), d.getSeconds()];
  py.globals.set('arg', JSON.stringify({ cdi, libre: m.libre | 0, n1: primero.length, fecha }));
  const plan = JSON.parse(py.runPython(`
import mkdisc, json, os
a = json.loads(arg)
mkdisc.FECHA = tuple(a['fecha'])
n2 = os.path.getsize('/out/BOR.PAK')
rel = mkdisc.relleno_cdi([a['n1'], n2], a['libre']) if a['cdi'] else 0
cab, fis, total = mkdisc.plan_iso(open('/dc/IP.BIN', 'rb').read(), [('1ST_READ.BIN', a['n1']), ('BOR.PAK', n2)],
                                  mkdisc.LBA_CDI if a['cdi'] else mkdisc.LBA_GDI, mkdisc.VOLUMEN, max(rel, 0))
open('/w/cab.bin', 'wb').write(cab)
if a['cdi']:
    open('/w/cabeza.bin', 'wb').write(mkdisc.cabeza_cdi())
    open('/w/pie.bin', 'wb').write(mkdisc.pie_cdi(total))
else:
    open('/w/pista1.bin', 'wb').write(mkdisc.pista1())
json.dumps({'fis': fis, 'total': total, 'relleno': rel, 'inicio': mkdisc.CDI_INICIO, 'gdi': mkdisc.texto_gdi(),
            'cd': mkdisc.CD_SECTORES, 'lba': mkdisc.LBA_CDI})
`));
  if (plan.relleno < 0) { const e = new Error('no cabe'); e.codigo = 'nocabe'; throw e; }
  const cab = py.FS.readFile('/w/cab.bin');
  const avance = (tot) => (n) => post({ type: 'progreso', fase: 'disco', k: n, tot });
  const info = { formato: m.formato, sectores: plan.total };
  if (cdi) {
    const cabeza = py.FS.readFile('/w/cabeza.bin'), pie = py.FS.readFile('/w/pie.bin');
    const size = plan.inicio + cabeza.length + plan.total * 2336 - 8 + pie.length;
    info.relleno_mb = Math.round(plan.relleno * S / 1048576);
    info.ocupado_mb = Math.round((plan.lba + plan.total) * S / 1048576);
    info.libre_mb = Math.round((plan.cd - plan.lba - plan.total) * S / 1048576);
    await emite(m.nombre || 'disc.cdi', size, trozosCdi(trozosIso(cab, plan.fis, primero), plan.total, plan.inicio, cabeza, pie), m.md5, avance(size));
  } else {
    const t3 = plan.total * S;
    await emite('disc.gdi', plan.gdi.length, [new TextEncoder().encode(plan.gdi)], m.md5);
    await emite('track01.iso', 300 * S, [py.FS.readFile('/w/pista1.bin')], m.md5);
    await emite('track02.raw', 300 * 2352, [new Uint8Array(300 * 2352)], m.md5);
    await emite('track03.iso', t3, (function* () { for (const t of trozosIso(cab, plan.fis, primero)) yield t.b; })(), m.md5, avance(t3));
  }
  post({ type: 'hecho', info });
}

let cola = Promise.resolve();
self.onmessage = (ev) => {
  const m = ev.data;
  if (m.type === 'ack') { const r = espera; espera = null; if (r) r(); return; }
  cola = cola.then(async () => {
    try {
      if (m.type === 'convertir') await convertir(m);
      else if (m.type === 'disco') await disco(m);
    } catch (e) {
      post({ type: 'error', text: String(e && e.message || e), codigo: e && e.codigo || 'otro' });
    }
  });
};
