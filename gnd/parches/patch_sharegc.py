"""Memoria (4111): la cache de scripts compartidos (patch_sharescripts) no se vaciaba nunca y cada
nivel dejaba ahi los scripts de sus enemigos (0,5-1 MB por nivel). Al descargar un nivel, se liberan
los scripts compartidos que ya no usa ningun modelo cargado. Uso: patch_sharegc.py <dir engine>"""
import sys, os
p = os.path.join(sys.argv[1], 'openbor.c')
s = open(p, encoding='latin-1').read()
if 'compat_shared_gc' in s:
    print('ya aplicado'); sys.exit(0)
assert 'compat-share scripts' in s, 'falta patch_sharescripts'

helper = r'''/* compat-share gc: libera los scripts compartidos que ningun modelo cargado usa */
static int compat_model_uses(s_model *m, void *interp)
{
    Script **p;
    size_t k;
    if(!m || !m->scripts) return 0;
    p = (Script **)m->scripts;
    for(k = 0; k < sizeof(s_scripts) / sizeof(Script *); k++)
        if(p[k] && p[k]->pinterpreter == interp) return 1;
    return 0;
}
static void compat_shared_gc(void)
{
    int i = 0, j, n = 0, used;
    void *ip;
    while(i < compat_nshared)
    {
        ip = compat_shared[i].s->pinterpreter;
        used = 0;
        for(j = 0; j < models_cached && !used; j++)
            if(model_cache[j].model && compat_model_uses(model_cache[j].model, ip)) used = 1;
        if(used) { i++; continue; }
        Script_Clear(compat_shared[i].s, 2);
        free(compat_shared[i].s);
        compat_shared[i] = compat_shared[--compat_nshared];
        n++;
    }
    printf("Scripts compartidos liberados: %d (quedan %d)\n", n, compat_nshared);
}

'''
k = 'void unload_level()\n{'
assert s.count(k) == 1
s = s.replace(k, helper + k)
k2 = '''        while(temp);
        printf("Done.\\n");
        getRamStatus(BYTES);'''
assert s.count(k2) == 1, 'unload_level Done'
s = s.replace(k2, '''        while(temp);
        compat_shared_gc();
        printf("Done.\\n");
        getRamStatus(BYTES);''')
open(p, 'w', encoding='latin-1').write(s)
print('aplicado')
