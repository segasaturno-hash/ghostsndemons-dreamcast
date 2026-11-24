"""Memoria (4111, Dreamcast): los modelos que carga un nivel al aparecer enemigos se cargaban con
unload = 0 y no se liberaban nunca, asi que la RAM se iba acumulando de nivel en nivel.
Aqui, una vez terminado el arranque (startup_done), todo modelo que NO estaba en 'load' en
models.txt se carga con la marca unload (bit 1) y unload_level() lo libera al acabar el nivel;
si el siguiente nivel lo necesita, lo vuelve a cargar. Los modelos 'load' (jugadores, etc.) no
cambian. COMPAT_NOLEVELUNLOAD=1 lo desactiva (PC). Uso: patch_levelunload.py <dir engine>"""
import sys, os
p = os.path.join(sys.argv[1], 'openbor.c')
s = open(p, encoding='latin-1').read()
if 'compat-levelunload' in s:
    print('ya aplicado'); sys.exit(0)
k = 's_model *load_cached_model(char *name, char *owner, char unload)\n{'
if s.count(k) != 1:
    k = 'static s_model *load_cached_model_real(char *name, char *owner, char unload)\n{'
assert s.count(k) == 1, 'no encuentro load_cached_model'
s = s.replace(k, k + '''
    /* compat-levelunload: tras el arranque, los modelos que no son 'load' se liberan al acabar el nivel */
    if(startup_done && !getenv("COMPAT_NOLEVELUNLOAD"))
    {
        int compat_ci = get_cached_model_index(name);
        if(compat_ci >= 0 && !model_cache[compat_ci].loadflag)
        {
            unload |= 3;   /* 1 = liberar el modelo, 2 = liberar sus sprites */
        }
    }
''', 1)
open(p, 'w', encoding='latin-1').write(s)
print('aplicado en', p)
