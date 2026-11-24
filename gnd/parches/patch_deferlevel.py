"""Memoria (4111, Dreamcast): un nivel de GnD nombra todos los enemigos de la fase (st1: 52 modelos,
14 MB) y el motor los cargaba todos al leer el .txt del nivel. Aqui, tras el arranque:
- 'load', 'spawn', 'item' y 'weapon' del nivel solo apuntan el modelo (indice de la cache);
  el modelo se carga cuando aparece (compat_model_ondemand, patch_ondemand).
- antes de cada carga bajo demanda, si el monton pasa de COMPAT_EVICT_KB (10,5 MB), se descargan los
  modelos que no usa ninguna entidad viva, que no son jugadores ni 'load' de models.txt y que no se
  han pedido en el ultimo segundo.
COMPAT_NOLEVELDEFER desactiva lo primero. Uso: patch_deferlevel.py <dir engine>"""
import sys, os
p = os.path.join(sys.argv[1], 'openbor.c')
s = open(p, encoding='latin-1').read()
if 'compat_defer_models' in s:
    print('ya aplicado'); sys.exit(0)
assert 'compat_model_ondemand' in s, 'falta patch_ondemand'

def rep(old, new, what, count=1):
    global s
    assert s.count(old) == count, what + ': %d' % s.count(old)
    s = s.replace(old, new)

# helper antes de load_level
rep('void load_level(char *filename)\n{', r'''/* compat-defer: en DC los modelos del nivel se cargan al aparecer */
static int compat_defer_models(void)
{
#ifdef DC
    return startup_done && !getenv("COMPAT_NOLEVELDEFER");
#else
    return 0;
#endif
}

void load_level(char *filename)
{''', 'load_level')

# load
rep('''            tempmodel = findmodel(GET_ARG(1));
            if (!tempmodel)
            {
                load_cached_model(GET_ARG(1), filename, GET_INT_ARG(2));
            }
            else
            {
                update_model_loadflag(tempmodel, GET_INT_ARG(2));
            }
            break;
        case CMD_LEVEL_ALPHAMASK:''', '''            tempmodel = findmodel(GET_ARG(1));
            if (!tempmodel)
            {
                if(!compat_defer_models())
                {
                    load_cached_model(GET_ARG(1), filename, GET_INT_ARG(2));
                }
            }
            else
            {
                update_model_loadflag(tempmodel, GET_INT_ARG(2));
            }
            break;
        case CMD_LEVEL_ALPHAMASK:''', 'level load')

# spawn
rep('''            else
            {
                tempmodel = load_cached_model(GET_ARG(1), filename, 0);
            }
            if(tempmodel)
            {
                next.name = tempmodel->name;
                next.index = get_cached_model_index(next.name);
                next.spawntype = 1;     //2011_03_23, DC; Spawntype 1 (level spawn).
                crlf = 1;
            }''', '''            else if(compat_defer_models() && get_cached_model_index(GET_ARG(1)) >= 0)
            {
                tempmodel = NULL;
                next.index = get_cached_model_index(GET_ARG(1));
                next.name = model_cache[next.index].name;
                next.spawntype = 1;
                crlf = 1;
            }
            else
            {
                tempmodel = load_cached_model(GET_ARG(1), filename, 0);
            }
            if(tempmodel)
            {
                next.name = tempmodel->name;
                next.index = get_cached_model_index(next.name);
                next.spawntype = 1;     //2011_03_23, DC; Spawntype 1 (level spawn).
                crlf = 1;
            }''', 'spawn')

# item
rep('''            else
            {
                tempmodel = load_cached_model(GET_ARG(1), filename, 0);
            }
            if(tempmodel)
            {
                next.item = tempmodel->name;''', '''            else if(compat_defer_models() && get_cached_model_index(GET_ARG(1)) >= 0)
            {
                tempmodel = NULL;
                next.itemindex = get_cached_model_index(GET_ARG(1));
                next.item = model_cache[next.itemindex].name;
            }
            else
            {
                tempmodel = load_cached_model(GET_ARG(1), filename, 0);
            }
            if(tempmodel)
            {
                next.item = tempmodel->name;''', 'item')

# weapon
rep('''            else
            {
                tempmodel = load_cached_model(GET_ARG(1), filename, 0);
            }
            if(tempmodel)
            {
                next.weapon = tempmodel->name;''', '''            else if(compat_defer_models() && get_cached_model_index(GET_ARG(1)) >= 0)
            {
                tempmodel = NULL;
                next.weaponindex = get_cached_model_index(GET_ARG(1));
                next.weapon = model_cache[next.weaponindex].name;
            }
            else
            {
                tempmodel = load_cached_model(GET_ARG(1), filename, 0);
            }
            if(tempmodel)
            {
                next.weapon = tempmodel->name;''', 'weapon')

# desalojo + marca de uso en compat_model_ondemand
rep('''s_model *compat_model_ondemand(char *name, int index)
{''', r'''#define COMPAT_STAMPS 1024
static u32 compat_stamp[COMPAT_STAMPS];
static void compat_touch(s_model *m)
{
    if(m && m->index >= 0 && m->index < COMPAT_STAMPS) compat_stamp[m->index] = time + 1;
}
static void compat_evict_models(void)
{
#ifdef DC
    struct mallinfo mi = mallinfo();
    long lim = getenv("COMPAT_EVICT_KB") ? atol(getenv("COMPAT_EVICT_KB")) * 1024L : 10752L * 1024L;
    int c, e, n = 0, used;
    s_model *m;
    if(mi.uordblks < lim) return;
    for(c = 0; c < models_cached; c++)
    {
        m = model_cache[c].model;
        if(!m || model_cache[c].loadflag || m->type == TYPE_PLAYER || !(m->unload & 1)) continue;
        if(c < COMPAT_STAMPS && compat_stamp[c] && compat_stamp[c] + GAME_SPEED > time + 1) continue;
        used = 0;
        for(e = 0; e < ent_max && !used; e++)
        {
            entity *en = ent_list[e];
            if(en && en->exists && (en->model == m || en->defaultmodel == m)) used = 1;
        }
        if(used) continue;
        if(m->unload & 2) cache_model_sprites(m, 0);
        free_model(m);
        printf("\n");
        n++;
    }
    if(n)
    {
        compat_shared_gc();
        mi = mallinfo();
        printf("Desalojados %d modelos: monton en uso %d\n", n, (int)mi.uordblks);
    }
#endif
}

s_model *compat_model_ondemand(char *name, int index)
{''', 'ondemand head')
rep('''    if(m || !startup_done)
    {
        return m;
    }''', '''    if(m || !startup_done)
    {
        compat_touch(m);
        return m;
    }
    compat_evict_models();''', 'ondemand early')
rep('''    m = load_cached_model(n, "bajo demanda", 3);''', '''    m = load_cached_model(n, "bajo demanda", 3);
    compat_touch(m);''', 'ondemand load')

# compat_shared_gc se define antes de unload_level; necesita prototipo si va despues
if s.find('static void compat_shared_gc(void)\n{') > s.find('static void compat_evict_models(void)'):
    s = s.replace('#define COMPAT_STAMPS 1024', 'static void compat_shared_gc(void);\n#define COMPAT_STAMPS 1024', 1)

# malloc.h para mallinfo
rep('#ifdef DC\n#include "dc/dclayers.h"\n#endif\n', '#ifdef DC\n#include <malloc.h>\n#include "dc/dclayers.h"\n#endif\n', 'include')
open(p, 'w', encoding='latin-1').write(s)
print('aplicado')
