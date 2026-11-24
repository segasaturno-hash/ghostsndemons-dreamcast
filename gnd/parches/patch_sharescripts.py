"""Memoria (4111): los scripts de modelo que vienen de un fichero (script, keyscript, didhitscript...)
se compilaban una vez por modelo; GnD compila p. ej. data/chars/artur/player.c y key.c en Arthur,
Arthur2 y Lancelot. Aqui una cache por fichero guarda UNA copia compilada (no pertenece a ningun
modelo, nunca se libera) y cada modelo recibe Script_Copy de ella (comparte el interprete, tiene sus
propias variables: el mismo mecanismo que usa el motor para los modelos derivados).
Los @script en linea y el animationscript (con sus @cmd) no se tocan.
COMPAT_NOSHARE=1 en el entorno lo desactiva. Uso: patch_sharescripts.py <dir engine>"""
import sys, os
p = os.path.join(sys.argv[1], 'openbor.c')
s = open(p, encoding='latin-1').read()
if 'compat-share scripts' in s:
    print('ya aplicado'); sys.exit(0)

helper = r'''/* compat-share scripts: una copia compilada por fichero, compartida entre modelos */
#define COMPAT_SHARED_MAX 128
static struct { char path[256]; Script *s; } compat_shared[COMPAT_SHARED_MAX];
static int compat_nshared = 0;
static Script *compat_shared_script(char *path, char *scriptname)
{
    int i;
    Script *sc;
    if(getenv("COMPAT_NOSHARE")) return NULL;
    for(i = 0; i < compat_nshared; i++)
        if(stricmp(compat_shared[i].path, path) == 0) return compat_shared[i].s;
    if(compat_nshared >= COMPAT_SHARED_MAX || strlen(path) >= 256) return NULL;
    sc = calloc(1, sizeof(Script));
    if(!sc) return NULL;
    Script_Init(sc, scriptname, path, 1);
    if(!load_script(sc, path)) { Script_Clear(sc, 2); free(sc); return NULL; }
    Script_Compile(sc);
    strcpy(compat_shared[compat_nshared].path, path);
    compat_shared[compat_nshared].s = sc;
    compat_nshared++;
    return sc;
}

'''
k = 'size_t lcmHandleCommandScripts(ArgList *arglist, char *buf, Script *script, char *scriptname, char *filename, int compile, int first)\n{'
if s.count(k) != 1:
    # banco PC con traza de memoria: la funcion real se llama _real
    k = 'static size_t lcmHandleCommandScripts_real(ArgList *arglist, char *buf, Script *script, char *scriptname, char *filename, int compile, int first)\n{'
assert s.count(k) == 1, 'no encuentro lcmHandleCommandScripts'
pre = k.split('\n')[0]
# insertar el helper antes de la PRIMERA aparicion de la firma (declaracion o definicion)
first_sig = s.find('size_t lcmHandleCommandScripts')
first_sig = s.rfind('\n', 0, first_sig) + 1     # principio de la linea (puede llevar 'static ')
s = s[:first_sig] + helper + s[first_sig:]

old = '''    else
    {
        result = load_script(script, GET_ARGP(1));
    }
    if(result)
    {
        if(compile)'''
assert s.count(old) == 1, 'no encuentro la carga de script desde fichero'
s = s.replace(old, '''    else if(compile && compat_shared_script(GET_ARGP(1), scriptname))
    {
        /* compat-share scripts: comparte la copia compilada del fichero */
        Script_Copy(script, compat_shared_script(GET_ARGP(1), scriptname), 1);
        result = 1;
        compile = 0;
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
