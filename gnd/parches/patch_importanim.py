"""Memoria: 'animationscript <archivo>' pega el archivo entero en el script de animacion de
cada modelo y lo compila una vez por modelo (GnD: data/scripts/velo.c en 90 modelos, ~3 MB
por copia en PC). Si el archivo no define main(), se usa '#import "archivo"' y el motor lo
compila una sola vez (ImportCache). Con main() se mantiene el comportamiento original.
COMPAT_NOIMPORT=1 en el entorno lo desactiva (para comparar). Uso: patch_importanim.py <engine>"""
import sys, os
p = os.path.join(sys.argv[1], 'openbor.c')
s = open(p, encoding='latin-1').read()
if 'compat-import animationscript' in s:
    print('ya aplicado'); sys.exit(0)

helper = r'''#include <ctype.h>
/* compat-import animationscript: biblioteca sin main() -> #import (se compila una vez) */
static int compat_file_has_main(char *path)
{
    char *b = NULL, *q;
    size_t sz = 0;
    int found = 1;
    if(buffer_pakfile(path, &b, &sz) != 1 || !b) return 1;
    found = 0;
    for(q = b; *q; q++)
    {
        char *r = q + 4;
        if(tolower((unsigned char)q[0]) != 'm' || tolower((unsigned char)q[1]) != 'a' ||
           tolower((unsigned char)q[2]) != 'i' || tolower((unsigned char)q[3]) != 'n') continue;
        if(q > b && (isalnum((unsigned char)q[-1]) || q[-1] == '_')) continue;
        while(*r == ' ' || *r == '\t') r++;
        if(*r == '(') { found = 1; break; }
    }
    free(b);
    return found;
}

'''
k = 'size_t lcmHandleCommandScripts(ArgList *arglist, char *buf, Script *script, char *scriptname, char *filename, int compile, int first)\n{'
assert s.count(k) == 1
s = s.replace(k, helper + k)

old = '''    else
    {
        result = load_script(script, GET_ARGP(1));
    }
    if(result)
    {
        if(compile)'''
assert s.count(old) == 1
s = s.replace(old, '''    else if(stricmp(scriptname, "animationscript") == 0 && !getenv("COMPAT_NOIMPORT") && !compat_file_has_main(GET_ARGP(1)))
    {
        char imp[512];
        snprintf(imp, sizeof(imp), "#import \\"%s\\"\\n", GET_ARGP(1));
        result = Script_AppendText(script, imp, filename);
    }
    else
    {
        result = load_script(script, GET_ARGP(1));
    }
    if(result)
    {
        if(compile)''')
open(p, 'w', encoding='latin-1').write(s)
print('aplicado en', p)
