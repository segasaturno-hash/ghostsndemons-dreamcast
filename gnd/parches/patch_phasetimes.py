"""Diagnostico DC: cronometro por fases de la carga de modelos (sprites, sonido, lectura del pak).
Las fases de scripts (init/analizar/compilar) estan en los envoltorios de openborscript.c.
Envuelve loadsprite, sound_load_sample y readpackfile renombrando el original a *_real.
Uso: patch_phasetimes.py <dir engine>"""
import sys, os
eng = sys.argv[1]

def wrap(rel, sig, realsig, body, slot):
    p = os.path.join(eng, rel)
    s = open(p, encoding='latin-1').read()
    if realsig.split('(')[0] in s:
        print(rel, 'ya'); return
    assert s.count(sig + '\n{') == 1, (rel, s.count(sig + '\n{'))
    proto = realsig + ';\n'
    w = ('#ifdef DC\nextern unsigned long long compat_phase_us[8];\nextern unsigned long long timer_us_gettime64(void);\n'
         'static ' + proto + sig + '\n{\n    unsigned long long t0 = timer_us_gettime64();\n    ' + body +
         '\n    compat_phase_us[%d] += timer_us_gettime64() - t0;\n    return r;\n}\n#define COMPAT_REAL_%d\n#endif\n' % (slot, slot))
    s = s.replace(sig + '\n{', w + '#ifdef DC\nstatic ' + realsig + '\n#else\n' + sig + '\n#endif\n{', 1)
    open(p, 'w', encoding='latin-1').write(s)
    print(rel, 'ok')

wrap('openbor.c', 'int loadsprite(char *filename, int ofsx, int ofsy, int bmpformat)',
     'int loadsprite_real(char *filename, int ofsx, int ofsy, int bmpformat)',
     'int r = loadsprite_real(filename, ofsx, ofsy, bmpformat);', 3)
wrap('source/gamelib/soundmix.c', 'int sound_load_sample(char *filename, char *packfilename, int iLog)',
     'int sound_load_sample_real(char *filename, char *packfilename, int iLog)',
     'int r = sound_load_sample_real(filename, packfilename, iLog);', 4)
wrap('source/gamelib/packfile.c', 'int readpackfile(int handle, void *buf, int len)',
     'int readpackfile_real(int handle, void *buf, int len)',
     'int r = readpackfile_real(handle, buf, len);', 5)
