"""Dreamcast (4111): capas de nivel por PVR (dc/dclayers.c).
- load_layer: en DC las capas sin agua ni mascara se cargan como baldosas PAL8 en VRAM
- background del nivel: tambien a VRAM
- free_level: las capas DC se liberan con dc_layers_reset()
- draw_scrolled_bg: las capas DC van a la cola del PVR en vez de a la cola de sprites
- update(): la pantalla de software se limpia con el color clave cuando hay capas DC
- set_color_correction: brillo por hardware (fundidos)
- packfile.c: cache del pak de 3 MB a 1 MB de VRAM
Uso: patch_dclayers.py <dir engine>"""
import sys, os

eng = sys.argv[1]
p = os.path.join(eng, 'openbor.c')
s = open(p, encoding='latin-1').read()
if 'dclayers.h' in s:
    print('ya aplicado'); sys.exit(0)

def rep(old, new, what):
    global s
    assert s.count(old) == 1, what + ': %d' % s.count(old)
    s = s.replace(old, new)

# include
rep('#include "openbor.h"\n', '#include "openbor.h"\n#ifdef DC\n#include "dc/dclayers.h"\n#endif\n', 'include')

# load_layer
rep('''    if(filename && level->layers[index].gfx.handle == NULL)
    {
        if(*maskfilename ||''', '''#ifdef DC
    if(filename && level->layers[index].gfx.handle == NULL && !*maskfilename &&
       !level->layers[index].drawmethod.water.watermode && !getenv("COMPAT_NODCLAYERS"))
    {
        level->layers[index].gfx.handle = dc_layer_load(filename,
            (level->layers[index].drawmethod.alpha > 0 || level->layers[index].drawmethod.transbg),
            level->layers[index].neon, &(level->layers[index].size.x), &(level->layers[index].size.y));
    }
#endif
    if(filename && level->layers[index].gfx.handle == NULL)
    {
        if(*maskfilename ||''', 'load_layer')

# background
rep('''                bgl->size.y = background->height;
                level->background = bgl;''', '''                bgl->size.y = background->height;
#ifdef DC
                {
                    void *compat_h = dc_layer_from_screen(background, 0);
                    if(compat_h) bgl->gfx.handle = compat_h;
                }
#endif
                level->background = bgl;''', 'background')

# free_level
rep('''        if(lv->layers[i].gfx.handle && lv->layers[i].gfx.handle != background)
        {''', '''#ifdef DC
        if(dc_layer_is(lv->layers[i].gfx.handle))
        {
            lv->layers[i].gfx.handle = NULL;
            continue;
        }
#endif
        if(lv->layers[i].gfx.handle && lv->layers[i].gfx.handle != background)
        {''', 'free_level')
rep('''    //offload textobjs
    for(i = 0; i < lv->numtextobjs; i++)''', '''#ifdef DC
    lv->layers[0].gfx.handle = NULL;
    dc_layers_reset();
#endif
    //offload textobjs
    for(i = 0; i < lv->numtextobjs; i++)''', 'free_level reset')

# draw_scrolled_bg
rep('''    compat_neon_used = 0; /* compat-2397 neon */
''', '''    compat_neon_used = 0; /* compat-2397 neon */
#ifdef DC
    dc_layers_set_neon(compat_neon_count);
#endif
''', 'neon')
rep('''        if(layer->gfx.screen->magic == screen_magic)
        {
            spriteq_add_screen(x + vpx, z + vpy, layer->z, layer->gfx.screen, &screenmethod, index);''', '''#ifdef DC
        if(dc_layer_is(layer->gfx.handle))
        {
            dc_layer_queue(layer->gfx.handle, x + vpx, z + vpy, layer->z, screenmethod.xrepeat, screenmethod.yrepeat,
                           screenmethod.xspan, screenmethod.yspan, screenmethod.alpha, layer->neon, vpx, vpy, vpw, vph);
            continue;
        }
#endif
        if(layer->gfx.screen->magic == screen_magic)
        {
            spriteq_add_screen(x + vpx, z + vpy, layer->z, layer->gfx.screen, &screenmethod, index);''', 'queue')

# update()
rep('''    /************ gfx queueing ************/

    clearscreen(vscreen);
''', '''    /************ gfx queueing ************/

#ifdef DC
    dc_layers_frame_begin();
    if(ingame == 1 && !pause && level && dc_layers_loaded())
    {
        dc_fill_screen_key(vscreen);
    }
    else
#endif
    clearscreen(vscreen);
''', 'update')

# set_color_correction
rep('''int set_color_correction(int gm, int br)
{
#if WII''', '''int set_color_correction(int gm, int br)
{
#if DC
    dc_set_color_correction(gm, br);
    return 1;
#elif WII''', 'color')

open(p, 'w', encoding='latin-1').write(s)

p2 = os.path.join(eng, 'source', 'gamelib', 'packfile.c')
s2 = open(p2, encoding='latin-1').read()
old = '#ifndef OPENDINGUX\n#define CACHEBLOCKS    (96)'
if old in s2:
    s2 = s2.replace(old, '#if DC\n#define CACHEBLOCKS    (32)   /* 1 MB de VRAM: el resto para las capas */\n#elif !defined(OPENDINGUX)\n#define CACHEBLOCKS    (96)')
    open(p2, 'w', encoding='latin-1').write(s2)
print('aplicado')
