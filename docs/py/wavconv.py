#!/usr/bin/env python3
"""Adelgaza los WAV de un .pak de OpenBOR para Dreamcast.
 - estereo con los dos canales iguales (mono duplicado) -> mono (no se pierde nada; el motor
   reparte el sonido mono por los dos altavoces)
 - estereo de verdad -> se queda en estereo
 - mas de 22050 Hz -> 22050 Hz (el mezclador de DC trabaja a 22050)
 - 16 bits -> 8 bits
Uso: wavconv.py <entrada.pak> <salida.pak>"""
import sys, struct, audioop

RATE = 22050

def read_pak(path):
    data = open(path, 'rb').read()
    toff = struct.unpack_from('<I', data, len(data) - 4)[0]
    ents, p = [], toff
    while p + 12 <= len(data) - 4:
        ln, st, sz = struct.unpack_from('<III', data, p)
        if ln == 0:
            break
        name = data[p + 12:p + ln].split(b'\0')[0]
        ents.append([name, st, sz])
        p += ln
    return data, ents, min(e[1] for e in ents) if ents else 8

def parse_wav(d):
    if d[:4] != b'RIFF' or d[8:12] != b'WAVE':
        return None
    i, fmt, pcm = 12, None, None
    while i < len(d) - 8:
        cid, cl = d[i:i + 4], struct.unpack('<I', d[i + 4:i + 8])[0]
        if cid == b'fmt ':
            fmt = struct.unpack('<HHIIHH', d[i + 8:i + 24])
        elif cid == b'data':
            pcm = d[i + 8:i + 8 + cl]
        i += 8 + cl + (cl & 1)
    if not fmt or pcm is None or fmt[0] != 1:
        return None
    return fmt[1], fmt[2], fmt[5], pcm

def make_wav(ch, rate, bits, pcm):
    ba = ch * bits // 8
    fmt = struct.pack('<HHIIHH', 1, ch, rate, rate * ba, ba, bits)
    body = b'WAVE' + b'fmt ' + struct.pack('<I', 16) + fmt + b'data' + struct.pack('<I', len(pcm)) + pcm
    if len(pcm) & 1:
        body += b'\0'
    return b'RIFF' + struct.pack('<I', len(body)) + body

def convert(d):
    w = parse_wav(d)
    if not w:
        return d, None
    ch, rate, bits, pcm = w
    width = bits // 8
    pcm = pcm[:len(pcm) - len(pcm) % (width * ch)]
    s = audioop.bias(pcm, 1, -128) if width == 1 else pcm      # 8 bits WAV = sin signo
    if width == 2:
        s = audioop.lin2lin(s, 2, 1)
        width = 1
    if ch == 2:
        l = audioop.tomono(s, 1, 1, 0)
        r = audioop.tomono(s, 1, 0, 1)
        if audioop.rms(audioop.add(l, audioop.mul(r, 1, -1), 1), 1) < 2:
            s, ch = l, 1
    if rate > RATE:
        s, _ = audioop.ratecv(s, 1, ch, rate, RATE, None)
        rate = RATE
    out = make_wav(ch, rate, 8, audioop.bias(s, 1, 128))
    return (out, (ch, rate)) if len(out) < len(d) else (d, None)

def main():
    src, dst = sys.argv[1], sys.argv[2]
    data, ents, first = read_pak(src)
    out = bytearray(data[:first])
    table = bytearray()
    before = after = n = 0
    for name, st, sz in ents:
        blob = data[st:st + sz]
        if name.lower().endswith(b'.wav'):
            new, info = convert(blob)
            before += len(blob)
            after += len(new)
            if info:
                n += 1
            blob = new
        pos = len(out)
        out += blob
        rec = struct.pack('<II', pos, len(blob)) + name + b'\0'
        table += struct.pack('<I', len(rec) + 4) + rec
    toff = len(out)
    out += table + struct.pack('<I', toff)
    open(dst, 'wb').write(out)
    print('WAV convertidos: %d; %d KB -> %d KB; pak %d -> %d bytes' % (n, before // 1024, after // 1024, len(data), len(out)))

if __name__ == '__main__':
    main()
