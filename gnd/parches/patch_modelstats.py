"""Diagnostico (4111, DC): tras cargar cada modelo imprime cuanta RAM ha costado y cuanto de eso son
pixeles de sprites (+ cuantos sprites). Uso: patch_modelstats.py <dir engine>"""
import sys, os
p = os.path.join(sys.argv[1], 'openbor.c')
s = open(p, encoding='latin-1').read()
if 'compat_sprite_bytes' in s:
    print('ya aplicado'); sys.exit(0)

def rep(old, new, what):
    global s
    assert s.count(old) == 1, what + ': %d' % s.count(old)
    s = s.replace(old, new)

rep('''    curr = malloc(sizeof(*curr));
    curr->sprite = malloc(size);''', '''    curr = malloc(sizeof(*curr));
    curr->sprite = malloc(size);
    compat_sprite_bytes += size;
    compat_sprite_count++;''', 'loadsprite')

rep('s_model *load_cached_model(char *name, char *owner, char unload)\n{', r'''/* compat-modelstats */
long compat_sprite_bytes = 0, compat_sprite_count = 0;
static s_model *load_cached_model_real(char *name, char *owner, char unload);
s_model *load_cached_model(char *name, char *owner, char unload)
{
    s_model *m;
#ifdef DC
    struct mallinfo a = mallinfo(), b;
    long sb = compat_sprite_bytes, sc = compat_sprite_count;
#endif
    m = load_cached_model_real(name, owner, unload);
#ifdef DC
    b = mallinfo();
    printf("  [%s] %d KB (sprites %ld: %ld KB) -> monton %d KB\n", name, (int)(b.uordblks - a.uordblks) / 1024,
           compat_sprite_count - sc, (compat_sprite_bytes - sb) / 1024, (int)b.uordblks / 1024);
#endif
    return m;
}
static s_model *load_cached_model_real(char *name, char *owner, char unload)
{''', 'load_cached_model')
rep('#ifdef DC\n#include <malloc.h>\n', 'extern long compat_sprite_bytes, compat_sprite_count;\n#ifdef DC\n#include <malloc.h>\n', 'extern')
open(p, 'w', encoding='latin-1').write(s)
print('aplicado')
