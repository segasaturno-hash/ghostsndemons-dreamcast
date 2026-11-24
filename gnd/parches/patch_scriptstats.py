"""Diagnostico (4111, DC): cuanta RAM se queda en scripts al cargar modelos: Script_Init (variables),
Script_AppendText (analizar el texto) y Script_Compile. Se suma a la linea de patch_modelstats.
Uso: patch_scriptstats.py <dir engine>"""
import sys, os
eng = sys.argv[1]
p = os.path.join(eng, 'openborscript.c')
s = open(p, encoding='latin-1').read()
if 'compat_scr_bytes' in s:
    print('ya aplicado'); sys.exit(0)

def rep(old, new, what):
    global s
    assert s.count(old) == 1, what + ': %d' % s.count(old)
    s = s.replace(old, new)

rep('int Script_AppendText(Script *pscript, char *text, char *path)\n{', '#ifdef DC\nstatic\n#endif\nint Script_AppendText(Script *pscript, char *text, char *path)\n{', 'append')
rep('int Script_Compile(Script *pscript)\n{', '#ifdef DC\nstatic\n#endif\nint Script_Compile(Script *pscript)\n{', 'compile')
rep('void Script_Init(Script *pscript, char *theName, char *comment, int first)\n{', r'''/* compat-scriptstats */
#ifdef DC
#include <malloc.h>
long compat_scr_bytes[3] = {0, 0, 0};   /* init, texto, compilar */
static void Script_Init_real(Script *pscript, char *theName, char *comment, int first);
static int Script_AppendText_real(Script *pscript, char *text, char *path);
static int Script_Compile_real(Script *pscript);
void Script_Init(Script *pscript, char *theName, char *comment, int first)
{
    struct mallinfo a = mallinfo();
    Script_Init_real(pscript, theName, comment, first);
    compat_scr_bytes[0] += mallinfo().uordblks - a.uordblks;
}
int Script_AppendText(Script *pscript, char *text, char *path)
{
    struct mallinfo a = mallinfo();
    int r = Script_AppendText_real(pscript, text, path);
    compat_scr_bytes[1] += mallinfo().uordblks - a.uordblks;
    return r;
}
int Script_Compile(Script *pscript)
{
    struct mallinfo a = mallinfo();
    int r = Script_Compile_real(pscript);
    compat_scr_bytes[2] += mallinfo().uordblks - a.uordblks;
    return r;
}
#define Script_Init Script_Init_real
#define Script_AppendText Script_AppendText_real
#define Script_Compile Script_Compile_real
static
#endif
void Script_Init(Script *pscript, char *theName, char *comment, int first)
{''', 'init')
# deshacer los #define tras la ultima definicion para el resto del fichero
rep('int Script_IsInitialized(Script *pscript)\n{', '#ifdef DC\n#undef Script_Init\n#undef Script_AppendText\n#undef Script_Compile\n#endif\nint Script_IsInitialized(Script *pscript)\n{', 'undef')
open(p, 'w', encoding='latin-1').write(s)

p2 = os.path.join(eng, 'openbor.c')
s = open(p2, encoding='latin-1').read()
rep('''    long sb = compat_sprite_bytes, sc = compat_sprite_count;
#endif''', '''    long sb = compat_sprite_bytes, sc = compat_sprite_count;
    long s0 = compat_scr_bytes[0], s1 = compat_scr_bytes[1], s2 = compat_scr_bytes[2];
#endif''', 'stats vars')
rep('''           compat_sprite_count - sc, (compat_sprite_bytes - sb) / 1024, (int)b.uordblks / 1024);''',
    '''           compat_sprite_count - sc, (compat_sprite_bytes - sb) / 1024, (int)b.uordblks / 1024);
    printf("      scripts: variables %ld KB, texto %ld KB, compilado %ld KB\\n", (compat_scr_bytes[0] - s0) / 1024,
           (compat_scr_bytes[1] - s1) / 1024, (compat_scr_bytes[2] - s2) / 1024);''', 'stats print')
rep('extern long compat_sprite_bytes, compat_sprite_count;\n', 'extern long compat_sprite_bytes, compat_sprite_count;\nextern long compat_scr_bytes[3];\n', 'extern')
open(p2, 'w', encoding='latin-1').write(s)
print('aplicado')
