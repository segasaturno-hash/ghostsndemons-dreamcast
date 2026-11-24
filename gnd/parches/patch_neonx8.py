"""Compatibilidad 2397: en modo PIXEL_x8 (16/32 bits con paletas por imagen) las capas
neon de la 4111 se pintan con 'neontable' (la paleta del FONDO). GnD usa el panel entero
como neon y sale con colores de otra imagen. Aqui cada capa neon usa SU paleta, con el
ciclo de los indices 128-135 como el modo 8 bits. Uso: patch_neonx8.py <dir engine>"""
import sys, os
c = os.path.join(sys.argv[1], 'openbor.c')
s = open(c, encoding='latin-1').read()
if 'compat-2397 neon' in s:
    print('ya aplicado'); sys.exit(0)

# 1) contador global del ciclo neon
a = '        neon_count += 2;\n'
assert s.count(a) == 1
s = s.replace(a, a + '        compat_neon_count = neon_count; /* compat-2397 neon */\n')

# 2) declaraciones globales antes de update_scrolled_bg
b = 'void update_scrolled_bg()\n{'
assert s.count(b) == 1
s = s.replace(b, '''/* compat-2397 neon: paletas propias para capas neon en PIXEL_x8 */
#define COMPAT_NEON_SLOTS 32
static int compat_neon_count = 0;
static unsigned char compat_neon_pal[COMPAT_NEON_SLOTS][MAX_PAL_SIZE];
static int compat_neon_used = 0;

static unsigned char *compat_neon_table(s_layer *layer)
{
    unsigned char *src = NULL, *dst;
    int i, pb = pixelbytes[(int)screenformat];
    if(layer->gfx.screen && layer->gfx.screen->magic == screen_magic) src = layer->gfx.screen->palette;
    else if(layer->gfx.sprite && layer->gfx.sprite->magic == sprite_magic) src = layer->gfx.sprite->palette;
    if(!src || compat_neon_used >= COMPAT_NEON_SLOTS) return neontable;
    dst = compat_neon_pal[compat_neon_used++];
    memcpy(dst, src, PAL_BYTES);
    for(i = 0; i < 8; i++)
        memcpy(dst + (128 + i) * pb, src + (128 + ((i + compat_neon_count) & 7)) * pb, pb);
    return dst;
}

''' + b)

# 3) reiniciar los huecos en cada dibujo del fondo
d = '''void draw_scrolled_bg()
{
    int index = 0, x, z, i = 0, j, l, m;
    s_layer *layer;
    int width, height;
'''
assert s.count(d) == 1
s = s.replace(d, d + '\n    compat_neon_used = 0; /* compat-2397 neon */\n')

# 4) usar la paleta propia en las capas neon
e = '''        if(layer->neon)
        {
            if(pixelformat != PIXEL_x8 || current_palette <= 0)
            {
                screenmethod.table = neontable;
            }
        }'''
assert s.count(e) == 1
s = s.replace(e, '''        if(layer->neon)
        {
            if(pixelformat == PIXEL_x8 && current_palette <= 0)
            {
                screenmethod.table = compat_neon_table(layer); /* compat-2397 neon */
            }
            else if(pixelformat != PIXEL_x8 || current_palette <= 0)
            {
                screenmethod.table = neontable;
            }
        }''')
open(c, 'w', encoding='latin-1').write(s)
print('aplicado en', c)
