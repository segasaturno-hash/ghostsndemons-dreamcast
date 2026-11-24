"""Memoria (4111, Dreamcast): carga de modelos bajo demanda.
Si en pleno juego se pide un modelo 'know' que no esta cargado (spawn por script, cambio de modelo,
transformaciones del jugador...), se carga en ese momento con la marca de descarga al acabar el
nivel. Los modelos de jugador se quedan sin esa marca (no pueden desaparecer entre niveles).
Asi models.txt solo necesita 'load' para el jugador inicial. Uso: patch_ondemand.py <dir engine>"""
import sys, os, re

def load(p):
    return open(p, encoding='latin-1').read()
def save(p, s):
    open(p, 'w', encoding='latin-1').write(s)

eng = sys.argv[1]
p = os.path.join(eng, 'openbor.c')
s = load(p)
if 'compat_model_ondemand' in s:
    print('ya aplicado'); sys.exit(0)

helper = r'''
/* compat-ondemand: modelo por nombre o indice de cache; si no esta cargado y ya termino el
   arranque, se carga ahora (se libera al acabar el nivel, salvo si es un jugador) */
s_model *compat_model_ondemand(char *name, int index)
{
    s_model *m = NULL;
    char *n;
    if(index >= 0 && index < models_cached)
    {
        m = model_cache[index].model;
    }
    else if(name)
    {
        m = findmodel(name);
    }
    if(m || !startup_done)
    {
        return m;
    }
    n = (index >= 0 && index < models_cached) ? model_cache[index].name : name;
    if(!n || get_cached_model_index(n) < 0)
    {
        return NULL;
    }
    printf("Carga bajo demanda: '%s'\n", n);
    m = load_cached_model(n, "bajo demanda", 3);
    if(m && m->type == TYPE_PLAYER)
    {
        update_model_loadflag(m, 0);
    }
    return m;
}

'''
k = 'void ent_set_model(entity *ent, char *modelname, int syncAnim)\n{'
assert s.count(k) == 1
s = s.replace(k, helper + k)
kd = 'int startup_done = 0;'
assert s.count(kd) == 1
s = s.replace(kd, kd + '\ns_model *compat_model_ondemand(char *name, int index); /* compat-ondemand */', 1)

# ent_set_model
a = '    m = findmodel(modelname);\n    if(m == NULL)\n    {\n        shutdown(1, "Model not found: \'%s\'", modelname);'
assert s.count(a) == 1, 'ent_set_model'
s = s.replace(a, a.replace('m = findmodel(modelname);', 'm = compat_model_ondemand(modelname, -1);'))

# spawn(): tras resolver el modelo por indice/nombre
a = '''        else if(name)
        {
            model = findmodel(name);
        }
    }
'''
assert s.count(a) == 1, 'spawn'
s = s.replace(a, a + '''    if(!model && (index >= 0 || name))
    {
        model = compat_model_ondemand(name, index);   /* compat-ondemand */
    }
''')

# set_model_ex
a = '''        else
        {
            newmodel = findmodel(modelname);
        }
    }
'''
assert s.count(a) == 1, 'set_model_ex'
s = s.replace(a, a + '''    if(!newmodel && (index >= 0 || modelname))
    {
        newmodel = compat_model_ondemand(modelname, index);   /* compat-ondemand */
    }
''')

# jugador: findmodel(player[i].name) y skipselect
n0 = s.count('model = findmodel(player[i].name);')
s = s.replace('model = findmodel(player[i].name);', 'model = compat_model_ondemand(player[i].name, -1);')
s = s.replace('model = skipselect[i][0] ? findmodel(skipselect[i]) :', 'model = skipselect[i][0] ? compat_model_ondemand(skipselect[i], -1) :')
print('jugador:', n0)
save(p, s)

# scripts
p2 = os.path.join(eng, 'openborscript.c')
s2 = load(p2)
n2 = s2.count('findmodel((char *)StrCache_Get(')
s2 = s2.replace('findmodel((char *)StrCache_Get(', 'compat_model_ondemand_s((char *)StrCache_Get(')
s2 = s2.replace('#include "openbor.h"', '#include "openbor.h"\n/* compat-ondemand */\ns_model *compat_model_ondemand(char *name, int index);\n#define compat_model_ondemand_s(n) compat_model_ondemand((n), -1)', 1)
assert 'compat_model_ondemand_s(n)' in s2, 'include de openborscript.h'
save(p2, s2)
print('scripts:', n2)
print('aplicado')
