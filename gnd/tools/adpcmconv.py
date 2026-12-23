#!/usr/bin/env python3
"""Efectos de sonido del pak -> ADPCM Yamaha de 4 bits (el de la AICA), para cargarlos en la RAM de sonido
y que los reproduzca la AICA por hardware (dc: soundmix.c, compat-aica).

Codificador: el mismo de KallistiOS (utils/wav2adpcm, pcm2adpcm). Cada canal se codifica aparte y se guardan
SEPARADOS (todo el izquierdo y luego el derecho), que es como los quiere snd_sfx_load_raw_buf.
WAV de salida: formato 0x14, 4 bits. Los efectos de mas de 65534 muestras por canal (limite de la AICA) se
dejan como estan (los mezcla la CPU). La musica (.bor/.ogg) no se toca.

Uso: adpcmconv.py <pak entrada> <pak salida>"""
import sys, os, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pakutil import read_pak, append_files, key

STEP = [230, 230, 230, 230, 307, 409, 512, 614]


def clamp(x, lo, hi):
    return hi if x > hi else (lo if x < lo else x)


def ymz_step(code, hist, step):
    delta = code & 7
    diff = clamp(((1 + (delta << 1)) * step) >> 3, 0, 32767)
    nv = hist - diff if code & 8 else hist + diff
    step = clamp((STEP[delta] * step) >> 8, 127, 24576)
    return clamp(nv, -32768, 32767), step


def encode(samples):
    """pcm2adpcm de KOS: la primera muestra va en el nibble alto del primer byte"""
    out = bytearray()
    hist, step, nib, buf = 0, 127, 0, 0
    for s in samples:
        d = (s & -8) - hist
        code = clamp((abs(d) << 16) // (step << 14), 0, 7)
        if d < 0:
            code |= 8
        if not nib:
            out.append((buf | (code << 4)) & 0xFF)
        else:
            buf = code & 15
        nib ^= 1
        hist, step = ymz_step(code, hist, step)
    return out


def parse_wav(b):
    if b[:4] != b'RIFF' or b[8:12] != b'WAVE':
        return None
    p, fmt, data = 12, None, None
    while p + 8 <= len(b):
        tag, sz = b[p:p + 4], struct.unpack_from('<I', b, p + 4)[0]
        if tag == b'fmt ':
            fmt = struct.unpack_from('<HHIIHH', b, p + 8)
        elif tag == b'data':
            data = b[p + 8:p + 8 + sz]
        p += 8 + sz + (sz & 1)
    if not fmt or data is None:
        return None
    return fmt, data


def main():
    src, dst = sys.argv[1], sys.argv[2]
    data, ents, toff = read_pak(src)
    files = []
    n = conv = keep = longs = 0
    before = after = 0
    for name, st, sz in ents:
        k = key(name)
        if not k.endswith('.wav'):
            continue
        n += 1
        w = parse_wav(data[st:st + sz])
        if not w:
            continue
        (fmtc, ch, rate, _, _, bits), pcm = w
        if fmtc != 1 or bits not in (8, 16) or ch not in (1, 2):
            continue
        if bits == 8:
            s = [(v - 128) << 8 for v in pcm]
        else:
            s = list(struct.unpack('<%dh' % (len(pcm) // 2), pcm[:len(pcm) // 2 * 2]))
        per = len(s) // ch
        if per > 65534 and ch == 2:
            keep += 1           # largos estereo: se quedan en PCM (los largos mono van por stream ADPCM)
            continue
        if per > 65534:
            longs += 1
        chans = [s[c::ch][:per] for c in range(ch)]
        enc = [encode(c) for c in chans]
        body = b''.join(bytes(e) for e in enc)
        hdr = (b'RIFF' + struct.pack('<I', 4 + 8 + 16 + 8 + len(body)) + b'WAVE' +
               b'fmt ' + struct.pack('<IHHIIHH', 16, 0x14, ch, rate, rate * ch // 2, ch, 4) +
               b'data' + struct.pack('<I', len(body)))
        files.append((k, hdr + body))
        before += len(pcm)
        after += len(body)
        conv += 1
    append_files(src, dst, files)
    print('WAV: %d; a ADPCM: %d (%d KB -> %d KB), de ellos largos por stream: %d; largos estereo en PCM: %d' %
          (n, conv, before // 1024, after // 1024, longs, keep))


if __name__ == '__main__':
    main()
