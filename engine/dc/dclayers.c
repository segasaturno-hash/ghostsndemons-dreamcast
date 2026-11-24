/*
 * Dreamcast: capas de nivel como texturas PAL8 del PVR (ver dclayers.h).
 */
#include <kos.h>
#include <malloc.h>
#include <dc/pvr.h>
#include <png.h>
#include "openbor.h"
#include "packfile.h"
#include "dclayers.h"
#include "dcsprites.h"

extern int PLAYER_MIN_Z, PLAYER_MAX_Z;     /* variables de openbor.c */

/* medidor de RAM para diagnosticos */
int compat_mem_now(void)
{
    return mallinfo().uordblks;
}

#define CELL        62          /* pixeles utiles por baldosa */
#define TILE        64          /* baldosa con 1 px de borde a cada lado */
#define ATLAS       512
#define ATLAS_TILES 64          /* (512/64)^2 */
#define MAX_ATLAS   24
#define VRAM_RESERVE (384 * 1024)   /* margen en VRAM (la cache de sprites ya tiene su bloque fijo de 1 MB) */
#define HASH_SIZE   4096
#define MAX_QUEUE   160
#define BANKS       3           /* el banco 3 (entradas 768..1023) es para los sprites nativos */

typedef struct dc_layer
{
    int magic;
    int width, height;
    int cols, rows;
    short *cells;               /* id de baldosa o -1 si vacia */
    int bank;
    int neon_base;              /* primera de las 8 entradas de neon, o -1 */
    unsigned short neon_orig[8];
    struct dc_layer *next;
} dc_layer;

typedef struct
{
    dc_layer *l;
    int x, y, z, xrep, yrep, xspan, yspan, alpha, neon;
    int cx0, cy0, cx1, cy1;     /* recorte (viewport) en coordenadas de juego */
} dc_qitem;

static dc_layer *layers = NULL;
static int nlayers = 0;

static pvr_ptr_t atlas[MAX_ATLAS];
static int natlas = 0;          /* atlas reservados (se conservan entre niveles) */
static int ntiles = 0;          /* baldosas usadas en el nivel actual */
static int full_warned = 0;

static unsigned int hkey1[HASH_SIZE], hkey2[HASH_SIZE];
static short hval[HASH_SIZE];

static unsigned short bankpal[BANKS][256];
static int bankused[BANKS];

static dc_qitem queue[MAX_QUEUE];
static int nqueue = 0;
static int neon_count = 0;
static float brightness = 1.0f;

static unsigned short tw[TILE];                 /* bits de 0..63 repartidos en posiciones pares */
static unsigned char tilebuf[TILE * TILE] __attribute__((aligned(32)));
static unsigned char twbuf[TILE * TILE] __attribute__((aligned(32)));

/* cabeceras compiladas: [atlas][banco][modo] */
#define NMODES 4
static pvr_poly_hdr_t hdrs[MAX_ATLAS][BANKS][NMODES];
static unsigned char hdr_ok[MAX_ATLAS][BANKS][NMODES];

static void init_once(void)
{
    static int done = 0;
    int i, j;
    if(done) return;
    done = 1;
    for(i = 0; i < TILE; i++)
    {
        unsigned short v = 0;
        for(j = 0; j < 6; j++) if(i & (1 << j)) v |= 1 << (2 * j);
        tw[i] = v;
    }
    memset(hval, 0xFF, sizeof(hval));
    pvr_set_pal_format(PVR_PAL_ARGB1555);
    printf("[dclayers] VRAM libre al empezar: %d KB\n", (int)(pvr_mem_available() / 1024));
}

void dc_layers_pvr_ready(void)
{
    init_once();
}

int dc_layer_is(void *handle)
{
    return handle && *(int *)handle == DC_LAYER_MAGIC;
}

int dc_layers_loaded(void)
{
    return nlayers;
}

void dc_layers_reset(void)
{
    dc_layer *l = layers, *n;
    while(l)
    {
        n = l->next;
        free(l->cells);
        free(l);
        l = n;
    }
    layers = NULL;
    nlayers = 0;
    ntiles = 0;
    dc_spr_flush_cache();          /* VRAM libre para las capas del nivel siguiente */
    full_warned = 0;
    memset(hval, 0xFF, sizeof(hval));
    memset(bankused, 0, sizeof(bankused));
    memset(bankpal, 0, sizeof(bankpal));
    nqueue = 0;
}

/* ------------------------------------------------------------------ paletas */

static unsigned short rgb1555(int r, int g, int b)
{
    return (unsigned short)(0x8000 | ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
}

static int pick_bank(void)
{
    int b, best = 0;
    for(b = 0; b < BANKS; b++)
    {
        if(bankused[b] == 0) bankused[b] = 1;   /* entrada 0 = transparente */
        if(256 - bankused[b] >= 64) return b;
        if(bankused[b] < bankused[best]) best = b;
    }
    return best;
}

/* devuelve la entrada del banco para un color (la crea si cabe; si no, la mas parecida) */
static int bank_color(int bank, unsigned short c)
{
    int i, best = 1, bd = 1 << 30;
    for(i = 1; i < bankused[bank]; i++)
        if(bankpal[bank][i] == c) return i;
    if(bankused[bank] < 256)
    {
        bankpal[bank][bankused[bank]] = c;
        pvr_set_pal_entry(bank * 256 + bankused[bank], c);
        return bankused[bank]++;
    }
    for(i = 1; i < 256; i++)
    {
        unsigned short p = bankpal[bank][i];
        int dr = ((p >> 10) & 31) - ((c >> 10) & 31);
        int dg = ((p >> 5) & 31) - ((c >> 5) & 31);
        int db = (p & 31) - (c & 31);
        int d = dr * dr + dg * dg + db * db;
        if(d < bd) { bd = d; best = i; }
    }
    return best;
}

/* ------------------------------------------------------------------ baldosas */

static int store_tile(int bank)
{
    unsigned int h1 = 2166136261u, h2 = (unsigned int)bank * 7919u + 1;
    int i, slot, id, blk, a;
    for(i = 0; i < TILE * TILE; i++)
    {
        h1 = (h1 ^ tilebuf[i]) * 16777619u;
        h2 = h2 * 31u + tilebuf[i] + (h2 >> 27);
    }
    h1 ^= (unsigned int)bank;
    slot = h1 & (HASH_SIZE - 1);
    while(hval[slot] >= 0)
    {
        if(hkey1[slot] == h1 && hkey2[slot] == h2) return hval[slot];
        slot = (slot + 1) & (HASH_SIZE - 1);
    }
    id = ntiles;
    a = id / ATLAS_TILES;
    if(a >= MAX_ATLAS) goto full;
    if(a >= natlas)
    {
        if(pvr_mem_available() < (size_t)(ATLAS * ATLAS + VRAM_RESERVE)) goto full;
        atlas[natlas] = pvr_mem_malloc(ATLAS * ATLAS);
        if(!atlas[natlas]) goto full;
        memset(hdr_ok[natlas], 0, sizeof(hdr_ok[natlas]));
        natlas++;
    }
    /* entrelazado PAL8: byte = tw(y) | tw(x) << 1 */
    for(i = 0; i < TILE * TILE; i++)
    {
        int y = i >> 6, x = i & 63;
        twbuf[tw[y] | (tw[x] << 1)] = tilebuf[i];
    }
    blk = id % ATLAS_TILES;
    pvr_txr_load(twbuf, (unsigned char *)atlas[a] + blk * TILE * TILE, TILE * TILE);
    ntiles++;
    hkey1[slot] = h1;
    hkey2[slot] = h2;
    hval[slot] = id;
    return id;
full:
    if(!full_warned)
    {
        printf("[dclayers] VRAM llena: %d baldosas, faltan capas por subir\n", ntiles);
        full_warned = 1;
    }
    return -1;
}

/* ------------------------------------------------------------------ lectura */

typedef struct
{
    int w, h;
    int transparent;
    unsigned char rgb[256][3];
    int ncolors;
    /* fuente de filas secuenciales */
    png_structp png;
    png_infop info;
    int fh;
    unsigned char *bmp;         /* alternativa: imagen completa (GIF, PNG entrelazado) */
} rowsrc;

static void png_rd(png_structp p, png_bytep out, png_size_t n)
{
    readpackfile(*(int *)png_get_io_ptr(p), out, n);
}

static void next_row(rowsrc *s, int y, unsigned char *dst)
{
    if(s->bmp) memcpy(dst, s->bmp + y * s->w, s->w);
    else png_read_row(s->png, dst, NULL);
}

static int open_png(rowsrc *s, char *filename)
{
    unsigned char sig[8];
    png_colorp pal;
    int np, i, ct;
    char fn[256];
    s->fh = openpackfile(filename, packfile);
    if(s->fh < 0)
    {
        snprintf(fn, sizeof(fn), "%s.png", filename);
        s->fh = openpackfile(fn, packfile);
        if(s->fh < 0) return 0;
    }
    if(readpackfile(s->fh, sig, 8) != 8 || png_sig_cmp(sig, 0, 8)) goto fail;
    s->png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if(!s->png) goto fail;
    s->info = png_create_info_struct(s->png);
    if(!s->info) goto fail;
    if(setjmp(png_jmpbuf(s->png))) goto fail;
    png_set_read_fn(s->png, &s->fh, png_rd);
    png_set_sig_bytes(s->png, 8);
    png_read_info(s->png, s->info);
    ct = png_get_color_type(s->png, s->info);
    if(png_get_bit_depth(s->png, s->info) != 8) goto fail;
    if(png_get_interlace_type(s->png, s->info) != PNG_INTERLACE_NONE) goto fail;
    s->w = png_get_image_width(s->png, s->info);
    s->h = png_get_image_height(s->png, s->info);
    if(ct == PNG_COLOR_TYPE_GRAY)
    {
        for(i = 0; i < 256; i++) s->rgb[i][0] = s->rgb[i][1] = s->rgb[i][2] = i;
    }
    else if(ct == PNG_COLOR_TYPE_PALETTE && png_get_PLTE(s->png, s->info, &pal, &np) == PNG_INFO_PLTE && pal)
    {
        memset(s->rgb, 0, sizeof(s->rgb));
        for(i = 0; i < np && i < 256; i++)
        {
            s->rgb[i][0] = pal[i].red;
            s->rgb[i][1] = pal[i].green;
            s->rgb[i][2] = pal[i].blue;
        }
    }
    else goto fail;
    s->rgb[0][0] = s->rgb[0][1] = s->rgb[0][2] = 0;     /* como readpng() */
    return 1;
fail:
    if(s->png) png_destroy_read_struct(&s->png, s->info ? &s->info : NULL, NULL);
    s->png = NULL;
    s->info = NULL;
    if(s->fh >= 0) closepackfile(s->fh);
    s->fh = -1;
    return 0;
}

static void close_src(rowsrc *s)
{
    if(s->png)
    {
        png_destroy_read_struct(&s->png, &s->info, NULL);
        s->png = NULL;
    }
    if(s->fh >= 0) closepackfile(s->fh);
    s->fh = -1;
}

/* engine palette (32 bits 0x00BBGGRR) -> rgb */
static void pal_from_engine(rowsrc *s, unsigned char *p)
{
    int i;
    for(i = 0; i < 256; i++)
    {
        unsigned int c = ((unsigned int *)p)[i];
        s->rgb[i][0] = c & 0xFF;
        s->rgb[i][1] = (c >> 8) & 0xFF;
        s->rgb[i][2] = (c >> 16) & 0xFF;
    }
}

/* convierte una imagen de filas a baldosas */
static dc_layer *build(rowsrc *s, int neon)
{
    dc_layer *l;
    unsigned char *rows[TILE];
    short remap[256];
    int i, x, y, cx, cy, ok = 1;
    int w = s->w, h = s->h;

    l = calloc(1, sizeof(*l));
    if(!l) return NULL;
    l->magic = DC_LAYER_MAGIC;
    l->width = w;
    l->height = h;
    l->cols = (w + CELL - 1) / CELL;
    l->rows = (h + CELL - 1) / CELL;
    l->cells = malloc(sizeof(short) * l->cols * l->rows);
    l->neon_base = -1;
    memset(rows, 0, sizeof(rows));
    for(i = 0; i < TILE; i++)
    {
        rows[i] = malloc(w + 2);    /* +1 a cada lado para el borde */
        if(!rows[i]) ok = 0;
    }
    if(!l->cells || !ok)
    {
        for(i = 0; i < TILE; i++) free(rows[i]);
        free(l->cells);
        free(l);
        return NULL;
    }

    l->bank = pick_bank();
    for(i = 0; i < 256; i++) remap[i] = -1;
    if(s->transparent) remap[0] = 0;
    if(neon && bankused[l->bank] + 8 <= 256)
    {
        l->neon_base = bankused[l->bank];
        for(i = 0; i < 8; i++)
        {
            unsigned short c = rgb1555(s->rgb[128 + i][0], s->rgb[128 + i][1], s->rgb[128 + i][2]);
            l->neon_orig[i] = c;
            bankpal[l->bank][l->neon_base + i] = c;
            pvr_set_pal_entry(l->bank * 256 + l->neon_base + i, c);
            remap[128 + i] = l->neon_base + i;
        }
        bankused[l->bank] += 8;
    }

    /* fila r de la ventana = fila de imagen cy*CELL-1+r. Primero se leen 63 filas (0..62) */
    for(cy = 0; cy < l->rows; cy++)
    {
        int y0 = cy * CELL - 1;
        if(cy == 0)
        {
            for(i = 1; i < TILE; i++)
            {
                y = y0 + i;
                if(y < h) next_row(s, y, rows[i] + 1);
                else if(s->transparent) memset(rows[i] + 1, 0, w);
                else memcpy(rows[i] + 1, rows[i - 1] + 1, w);
            }
            if(s->transparent) memset(rows[0] + 1, 0, w);
            else memcpy(rows[0] + 1, rows[1] + 1, w);
        }
        else
        {
            /* las dos ultimas filas del bloque anterior pasan a ser las dos primeras */
            unsigned char *t0 = rows[0], *t1 = rows[1];
            rows[0] = rows[TILE - 2];
            rows[1] = rows[TILE - 1];
            rows[TILE - 2] = t0;
            rows[TILE - 1] = t1;
            /* rows[2..63] se rellenan con las filas nuevas */
            for(i = 2; i < TILE; i++)
            {
                y = y0 + i;
                if(y < h) next_row(s, y, rows[i] + 1);
                else if(s->transparent) memset(rows[i] + 1, 0, w);
                else memcpy(rows[i] + 1, rows[i - 1] + 1, w);
            }
        }
        /* bordes izquierdo/derecho y paso a indices del banco */
        for(i = 0; i < TILE; i++)
        {
            unsigned char *r = rows[i] + 1;
            if(s->transparent) { r[-1] = 0; r[w] = 0; }
            else { r[-1] = r[0]; r[w] = r[w - 1]; }
        }
        for(cx = 0; cx < l->cols; cx++)
        {
            int x0 = cx * CELL - 1, empty = 1;
            for(y = 0; y < TILE; y++)
            {
                unsigned char *r = rows[y] + 1;
                unsigned char *d = tilebuf + y * TILE;
                for(x = 0; x < TILE; x++)
                {
                    int sx = x0 + x, idx;
                    if(sx > w) sx = w;          /* columna w = borde ya rellenado */
                    idx = r[sx];
                    if(remap[idx] < 0)
                    {
                        remap[idx] = bank_color(l->bank, rgb1555(s->rgb[idx][0], s->rgb[idx][1], s->rgb[idx][2]));
                    }
                    d[x] = (unsigned char)remap[idx];
                    if(d[x]) empty = 0;
                }
            }
            l->cells[cy * l->cols + cx] = empty ? -1 : store_tile(l->bank);
        }
    }
    for(i = 0; i < TILE; i++) free(rows[i]);

    l->next = layers;
    layers = l;
    nlayers++;
    return l;
}

void *dc_layer_load(char *filename, int transparent, int neon, int *width, int *height)
{
    rowsrc s;
    dc_layer *l = NULL;
    s_bitmap *bmp = NULL;

    if(screenformat != PIXEL_32 || pixelformat != PIXEL_x8) return NULL;
    init_once();
    memset(&s, 0, sizeof(s));
    s.fh = -1;
    s.transparent = transparent;
    if(!open_png(&s, filename))
    {
        /* GIF/PCX o PNG entrelazado: imagen completa con el cargador del motor */
        bmp = loadbitmap(filename, packfile, PIXEL_x8);
        if(!bmp) return NULL;
        s.w = bmp->width;
        s.h = bmp->height;
        s.bmp = (unsigned char *)bmp->data;
        pal_from_engine(&s, (unsigned char *)bmp->palette);
        s.rgb[0][0] = s.rgb[0][1] = s.rgb[0][2] = 0;
    }
    l = build(&s, neon);
    close_src(&s);
    if(bmp) freebitmap(bmp);
    if(l)
    {
        if(width) *width = l->width;
        if(height) *height = l->height;
        printf("[dclayers] %s %dx%d -> %d baldosas en total, banco %d (%d colores)\n",
               filename, l->width, l->height, ntiles, l->bank, bankused[l->bank]);
    }
    return l;
}

void *dc_layer_from_screen(void *screen, int transparent)
{
    s_screen *sc = (s_screen *)screen;
    rowsrc s;
    if(!sc || sc->pixelformat != PIXEL_x8 || screenformat != PIXEL_32) return NULL;
    init_once();
    memset(&s, 0, sizeof(s));
    s.fh = -1;
    s.transparent = transparent;
    s.w = sc->width;
    s.h = sc->height;
    s.bmp = (unsigned char *)sc->data;
    pal_from_engine(&s, (unsigned char *)sc->palette);
    s.rgb[0][0] = s.rgb[0][1] = s.rgb[0][2] = 0;
    return build(&s, 0);
}

/* ------------------------------------------------------------------ cola */

void dc_layers_frame_begin(void)
{
    nqueue = 0;
}

void dc_layers_set_neon(int n)
{
    neon_count = n;
}

int dc_layers_queued(void)
{
    return nqueue;
}

void dc_layer_queue(void *handle, int x, int y, int z, int xrep, int yrep, int xspan, int yspan,
                    int alpha, int neon, int vpx, int vpy, int vpw, int vph)
{
    dc_qitem *q;
    if(nqueue >= MAX_QUEUE || !dc_layer_is(handle)) return;
    q = &queue[nqueue++];
    q->l = (dc_layer *)handle;
    q->x = x; q->y = y; q->z = z;
    q->xrep = xrep; q->yrep = yrep;
    q->xspan = xspan > 0 ? xspan : q->l->width;
    q->yspan = yspan > 0 ? yspan : q->l->height;
    q->alpha = alpha;
    q->neon = neon;
    q->cx0 = vpx; q->cy0 = vpy; q->cx1 = vpx + vpw; q->cy1 = vpy + vph;
}

void dc_fill_screen_key(void *vscreen)
{
    s_screen *sc = (s_screen *)vscreen;
    dc_overlay_dirty = 0;
    unsigned int *p = (unsigned int *)sc->data;
    int n = sc->width * sc->height;
    while(n >= 4)
    {
        p[0] = DC_SCREEN_KEY; p[1] = DC_SCREEN_KEY; p[2] = DC_SCREEN_KEY; p[3] = DC_SCREEN_KEY;
        p += 4; n -= 4;
    }
    while(n--) *p++ = DC_SCREEN_KEY;
}

void dc_set_color_correction(int gm, int br)
{
    float f = (br + 256) / 256.0f;
    (void)gm;
    if(f < 0) f = 0;
    if(f > 1) f = 1;
    brightness = f;
}

float dc_get_brightness(void)
{
    return brightness;
}

/* ------------------------------------------------------------------ dibujo */

/* bancos de 256 que usan los fondos (desde el 0); el resto de la paleta es de los sprites nativos */
int dc_layers_banks_used(void)
{
    int b, n = 0;
    for(b = 0; b < BANKS; b++) if(bankused[b] > 1) n = b + 1;
    return n ? n : 1;
}

void dc_layers_update_palette(void)
{
    dc_layer *l;
    int i;
    for(l = layers; l; l = l->next)
    {
        if(l->neon_base < 0) continue;
        for(i = 0; i < 8; i++)
            pvr_set_pal_entry(l->bank * 256 + l->neon_base + i, l->neon_orig[(i + neon_count) & 7]);
    }
}

/* modo: 0 normal (premultiplicado), 1 mitad, 2 pantalla/aditivo, 3 multiplicar */
static int blend_mode(int alpha)
{
    switch(alpha)
    {
    case 0: return 0;
    case 1: return 2;           /* screen */
    case 2: return 3;           /* multiply */
    case 5: return 2;           /* dodge ~ aditivo */
    default: return 1;          /* overlay, hardlight, half */
    }
}

static pvr_poly_hdr_t *get_hdr(int a, int bank, int mode)
{
    pvr_poly_cxt_t cxt;
    if(!hdr_ok[a][bank][mode])
    {
        pvr_poly_cxt_txr(&cxt, PVR_LIST_TR_POLY, PVR_TXRFMT_PAL8BPP | PVR_TXRFMT_8BPP_PAL(bank),
                         ATLAS, ATLAS, atlas[a], PVR_FILTER_BILINEAR);
        cxt.depth.comparison = PVR_DEPTHCMP_ALWAYS;
        cxt.depth.write = PVR_DEPTHWRITE_DISABLE;
        cxt.txr.env = PVR_TXRENV_MODULATEALPHA;
        cxt.txr.uv_clamp = PVR_UVCLAMP_UV;
        cxt.gen.culling = PVR_CULLING_NONE;
        cxt.blend.src_enable = PVR_BLEND_DISABLE;
        cxt.blend.dst_enable = PVR_BLEND_DISABLE;
        switch(mode)
        {
        case 0:
        case 1:
            cxt.blend.src = PVR_BLEND_ONE;
            cxt.blend.dst = PVR_BLEND_INVSRCALPHA;
            break;
        case 2:
            cxt.blend.src = PVR_BLEND_ONE;
            cxt.blend.dst = PVR_BLEND_INVDESTCOLOR;     /* en destino: 1 - color fuente */
            break;
        default:
            cxt.blend.src = PVR_BLEND_DESTCOLOR;
            cxt.blend.dst = PVR_BLEND_INVSRCALPHA;
            break;
        }
        pvr_poly_compile(&hdrs[a][bank][mode], &cxt);
        hdr_ok[a][bank][mode] = 1;
    }
    return &hdrs[a][bank][mode];
}

static void quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint32 col)
{
    pvr_vertex_t v;
    v.argb = col; v.oargb = 0; v.z = 1.0f;
    v.flags = PVR_CMD_VERTEX;
    v.x = x0; v.y = y0; v.u = u0; v.v = v0; pvr_prim(&v, sizeof(v));
    v.x = x1; v.y = y0; v.u = u1; v.v = v0; pvr_prim(&v, sizeof(v));
    v.x = x0; v.y = y1; v.u = u0; v.v = v1; pvr_prim(&v, sizeof(v));
    v.flags = PVR_CMD_VERTEX_EOL;
    v.x = x1; v.y = y1; v.u = u1; v.v = v1; pvr_prim(&v, sizeof(v));
}

static int is_below(int z)
{
    return z < HOLE_Z;
}

static void draw_items(int first, int last, int below, float scale, float sx0, float sy0, float bright);

void dc_layers_draw(int below, float scale, float sx0, float sy0, float bright)
{
    draw_items(0, nqueue - 1, below, scale, sx0, sy0, bright);
}

/* para intercalar con los sprites (dcsprites.c) */
int dc_layers_qcount(void)
{
    return nqueue;
}
int dc_layers_qz(int i)
{
    return queue[i].z;
}
void dc_layer_draw_item(int i, float scale, float sx0, float sy0, float bright)
{
    draw_items(i, i, -1, scale, sx0, sy0, bright);
}

static void draw_items(int first, int last, int below, float scale, float sx0, float sy0, float bright)
{
    int qi, i, j, cx, cy;
    int cur_a = -1, cur_bank = -1, cur_mode = -1;
    for(qi = first; qi <= last; qi++)
    {
        dc_qitem *q = &queue[qi];
        dc_layer *l = q->l;
        int mode, a8, c8;
        uint32 col;
        if(below >= 0 && is_below(q->z) != below) continue;
        mode = blend_mode(q->alpha);
        a8 = (mode == 1) ? 128 : 255;
        c8 = (int)(bright * a8);
        if(mode == 2 || mode == 3) c8 = (int)(bright * 255);
        col = ((uint32)a8 << 24) | ((uint32)c8 << 16) | ((uint32)c8 << 8) | (uint32)c8;
        for(j = 0; j < q->yrep; j++)
        {
            int oy = q->y + j * q->yspan;
            int cy_a, cy_b;
            if(oy >= q->cy1 || oy + l->height <= q->cy0) continue;
            cy_a = (q->cy0 - oy) / CELL; if(cy_a < 0) cy_a = 0;
            cy_b = (q->cy1 - 1 - oy) / CELL; if(cy_b >= l->rows) cy_b = l->rows - 1;
            for(i = 0; i < q->xrep; i++)
            {
                int ox = q->x + i * q->xspan;
                int cx_a, cx_b;
                if(ox >= q->cx1 || ox + l->width <= q->cx0) continue;
                cx_a = (q->cx0 - ox) / CELL; if(cx_a < 0) cx_a = 0;
                cx_b = (q->cx1 - 1 - ox) / CELL; if(cx_b >= l->cols) cx_b = l->cols - 1;
                for(cy = cy_a; cy <= cy_b; cy++)
                {
                    for(cx = cx_a; cx <= cx_b; cx++)
                    {
                        int id = l->cells[cy * l->cols + cx];
                        int a, blk, bx, by, k;
                        float gx0, gy0, gx1, gy1, tu, tv;
                        if(id < 0) continue;
                        /* zona util de la baldosa en coordenadas de juego */
                        gx0 = ox + cx * CELL;
                        gy0 = oy + cy * CELL;
                        gx1 = gx0 + CELL; if(gx1 > ox + l->width) gx1 = ox + l->width;
                        gy1 = gy0 + CELL; if(gy1 > oy + l->height) gy1 = oy + l->height;
                        /* posicion de la baldosa en el atlas */
                        a = id / ATLAS_TILES;
                        blk = id % ATLAS_TILES;
                        bx = by = 0;
                        for(k = 0; k < 3; k++)
                        {
                            by |= ((blk >> (2 * k)) & 1) << k;
                            bx |= ((blk >> (2 * k + 1)) & 1) << k;
                        }
                        tu = bx * TILE + 1 - gx0;   /* u_texel = tu + gx */
                        tv = by * TILE + 1 - gy0;
                        /* recorte al viewport */
                        {
                            float x0 = gx0, y0 = gy0, x1 = gx1, y1 = gy1;
                            if(x0 < q->cx0) x0 = q->cx0;
                            if(y0 < q->cy0) y0 = q->cy0;
                            if(x1 > q->cx1) x1 = q->cx1;
                            if(y1 > q->cy1) y1 = q->cy1;
                            if(x1 <= x0 || y1 <= y0) continue;
                            if(a != cur_a || l->bank != cur_bank || mode != cur_mode)
                            {
                                pvr_prim(get_hdr(a, l->bank, mode), sizeof(pvr_poly_hdr_t));
                                cur_a = a; cur_bank = l->bank; cur_mode = mode;
                            }
                            quad(sx0 + x0 * scale, sy0 + y0 * scale, sx0 + x1 * scale, sy0 + y1 * scale,
                                 (tu + x0) / ATLAS, (tv + y0) / ATLAS, (tu + x1) / ATLAS, (tv + y1) / ATLAS, col);
                        }
                    }
                }
            }
        }
    }
}
