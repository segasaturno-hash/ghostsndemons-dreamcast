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
/* modo MITAD: el pixel-art del juego esta duplicado 2x2 (comprobado en todos los fondos grandes de los 7 niveles).
   Si la imagen es 2x2 exacta se guarda a la mitad: baldosa de 32x32 texeles (30 utiles = 60 px de juego), 4 veces menos
   VRAM, y se dibuja con filtro NEAREST (cada texel = 2x2 px de juego, igual que el original). Si no es exacta se
   vuelve al modo completo. Una atlas es de un solo modo. */
#define CELL_H      30
#define TILE_H      32
#define ATLAS       512
#define MAX_ATLAS   24
#define VRAM_RESERVE (384 * 1024)   /* margen en VRAM (la cache de sprites ya tiene su bloque fijo de 1 MB) */
#define HASH_SIZE   4096
#define MAX_QUEUE   160
#define BANKS       3           /* el banco 3 (entradas 768..1023) es para los sprites nativos */

typedef struct dc_layer
{
    int magic;
    int width, height;
    /* imagen pequena replicada kx x ky veces al cargar (ow x oh = tamano original, el que ve el motor): una capa de 16x16
       repetida 30x17 eran 510 quads por cuadro; replicada a 240x240 son unos 40 */
    int ow, oh, kx, ky;
    int cols, rows;
    int half, cell;             /* modo mitad; px de juego que cubre una baldosa (62 o 60) */
    char name[28];              /* cola del nombre de fichero (depuracion) */
    short *cells;               /* id de baldosa (atlas * 256 + hueco) o -1 si vacia */
    int bank;
    int neon_base;              /* primera de las 8 entradas de neon, o -1 */
    unsigned short neon_orig[8];
    struct dc_layer *next;
} dc_layer;

typedef struct
{
    dc_layer *l;
    int x, y, z, xrep, yrep, xspan, yspan, alpha, neon;
    int w, h;                   /* extension util de la capa en cada repeticion (la replicada, o la original si no se pudo agrupar) */
    int cx0, cy0, cx1, cy1;     /* recorte (viewport) en coordenadas de juego */
    int wmode, wamp, wtime;     /* agua (watermode 1/2): amplitud, tiempo de onda; 0 = sin agua */
    float wlen;                 /* paso del seno por linea (256 / longitud de onda) */
    int culled;                 /* tapada del todo por una capa opaca mas cercana: no se dibuja */
} dc_qitem;
int dc_lw_mode = 0, dc_lw_amp = 0, dc_lw_time = 0;     /* los pone el motor justo antes de dc_layer_queue */
float dc_lw_wavelength = 0;

static dc_layer *layers = NULL;
static int nlayers = 0;

static pvr_ptr_t atlas[MAX_ATLAS];
static int natlas = 0;          /* atlas reservados (se conservan entre niveles) */
static signed char atlas_kind[MAX_ATLAS];   /* -1 libre en este nivel, 0 completa, 1 mitad */
static short atlas_fill[MAX_ATLAS];         /* huecos usados */
static int cur_atlas[2] = { -1, -1 };       /* atlas que se esta llenando, por modo */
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
#define NMODES 10       /* 0..3 ruta antigua, 4..7 translucida con z, 8 opaca (OP), 9 recorte (PT) */
static unsigned char tile_op[MAX_ATLAS * 256];     /* baldosa sin ningun texel transparente: va a la lista OP */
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
    memset(atlas_kind, 0xFF, sizeof(atlas_kind));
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
    /* las atlas se devuelven a la VRAM al acabar el nivel. Antes se guardaban para reutilizarlas y la VRAM se quedaba
       ocupada con el maximo de capas visto en toda la partida: al llegar al jefe final tras jugar las fases anteriores
       no cabian 3 paginas de su paquete de sprites (caian a la ruta lenta). Cada nivel pide solo las que usa. */
    if(natlas > 0)
    {
        int a;
        pvr_wait_render_done();
        for(a = 0; a < natlas; a++)
            if(atlas[a]) { pvr_mem_free(atlas[a]); atlas[a] = NULL; }
        printf("[dclayers] %d atlas devueltas: VRAM libre %d KB\n", natlas, (int)(pvr_mem_available() / 1024));
        natlas = 0;
    }
    memset(atlas_kind, 0xFF, sizeof(atlas_kind));
    memset(atlas_fill, 0, sizeof(atlas_fill));
    cur_atlas[0] = cur_atlas[1] = -1;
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

/* atlas nueva (o una ya reservada sin asignar en este nivel) para el modo half; -1 si no cabe */
static int new_atlas(int half)
{
    int a;
    for(a = 0; a < natlas; a++) if(atlas_kind[a] < 0) break;
    if(a >= natlas)
    {
        if(natlas >= MAX_ATLAS) return -1;
        if(pvr_mem_available() < (size_t)(ATLAS * ATLAS + VRAM_RESERVE)) return -1;
        atlas[natlas] = pvr_mem_malloc(ATLAS * ATLAS);
        if(!atlas[natlas]) return -1;
        natlas++;
        a = natlas - 1;
    }
    atlas_kind[a] = (signed char)half;
    atlas_fill[a] = 0;
    memset(hdr_ok[a], 0, sizeof(hdr_ok[a]));
    cur_atlas[half] = a;
    return a;
}

static int store_tile(int bank, int half, int opaque)
{
    unsigned int h1 = 2166136261u, h2 = (unsigned int)bank * 7919u + 1 + (unsigned int)half * 104729u;
    int i, slot, id, blk, a;
    int T = half ? TILE_H : TILE, n = T * T, per = half ? 256 : 64;
    for(i = 0; i < n; i++)
    {
        h1 = (h1 ^ tilebuf[i]) * 16777619u;
        h2 = h2 * 31u + tilebuf[i] + (h2 >> 27);
    }
    h1 ^= (unsigned int)bank + (unsigned int)half * 977u;
    slot = h1 & (HASH_SIZE - 1);
    while(hval[slot] >= 0)
    {
        if(hkey1[slot] == h1 && hkey2[slot] == h2) return hval[slot];
        slot = (slot + 1) & (HASH_SIZE - 1);
    }
    a = cur_atlas[half];
    if(a < 0 || atlas_fill[a] >= per)
    {
        a = new_atlas(half);
        if(a < 0) goto full;
    }
    /* entrelazado PAL8: byte = tw(y) | tw(x) << 1 */
    for(i = 0; i < n; i++)
    {
        int y = i / T, x = i % T;
        twbuf[tw[y] | (tw[x] << 1)] = tilebuf[i];
    }
    blk = atlas_fill[a]++;
    id = a * 256 + blk;
    tile_op[id] = (unsigned char)opaque;
    pvr_txr_load(twbuf, (unsigned char *)atlas[a] + blk * n, n);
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
    int inexact;                /* modo mitad: se ha visto un pixel que rompe el 2x2 */
    unsigned char *t1, *t2;     /* filas de origen en modo mitad */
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

/* fila y de trabajo (en modo mitad: cada fila es 2 filas de origen submuestreadas, comprobando el 2x2) */
static void work_row(rowsrc *s, int half, int y, unsigned char *dst, int W)
{
    int k;
    if(!half)
    {
        next_row(s, y, dst);
        return;
    }
    next_row(s, 2 * y, s->t1);
    next_row(s, 2 * y + 1, s->t2);
    if(memcmp(s->t1, s->t2, s->w)) s->inexact = 1;
    for(k = 0; k < W; k++)
    {
        dst[k] = s->t1[2 * k];
        if(s->t1[2 * k + 1] != s->t1[2 * k]) s->inexact = 1;
    }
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
static dc_layer *build(rowsrc *s, int neon, int half)
{
    dc_layer *l;
    unsigned char *rows[TILE];
    short remap[256];
    int i, x, y, cx, cy, ok = 1;
    int bank_snap[BANKS];
    int T = half ? TILE_H : TILE, C = half ? CELL_H : CELL;
    int w = half ? s->w / 2 : s->w, h = half ? s->h / 2 : s->h;     /* tamano de trabajo */

    l = calloc(1, sizeof(*l));
    if(!l) return NULL;
    l->magic = DC_LAYER_MAGIC;
    l->width = s->w;
    l->height = s->h;
    l->ow = s->w;
    l->oh = s->h;
    l->kx = l->ky = 1;
    l->half = half;
    l->cell = half ? CELL_H * 2 : CELL;
    l->cols = (w + C - 1) / C;
    l->rows = (h + C - 1) / C;
    l->cells = malloc(sizeof(short) * l->cols * l->rows);
    l->neon_base = -1;
    s->inexact = 0;
    s->t1 = s->t2 = NULL;
    if(half)
    {
        s->t1 = malloc(s->w);
        s->t2 = malloc(s->w);
        if(!s->t1 || !s->t2) ok = 0;
    }
    memset(rows, 0, sizeof(rows));
    for(i = 0; i < T; i++)
    {
        rows[i] = malloc(w + 2);    /* +1 a cada lado para el borde */
        if(!rows[i]) ok = 0;
    }
    if(!l->cells || !ok)
    {
        for(i = 0; i < T; i++) free(rows[i]);
        free(s->t1); free(s->t2); s->t1 = s->t2 = NULL;
        free(l->cells);
        free(l);
        return NULL;
    }

    memcpy(bank_snap, bankused, sizeof(bank_snap));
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

    /* fila r de la ventana = fila de imagen cy*C-1+r. Primero se leen T-1 filas (0..T-2) */
    for(cy = 0; cy < l->rows; cy++)
    {
        int y0 = cy * C - 1;
        if(cy == 0)
        {
            for(i = 1; i < T; i++)
            {
                y = y0 + i;
                if(y < h) work_row(s, half, y, rows[i] + 1, w);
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
            rows[0] = rows[T - 2];
            rows[1] = rows[T - 1];
            rows[T - 2] = t0;
            rows[T - 1] = t1;
            /* rows[2..T-1] se rellenan con las filas nuevas */
            for(i = 2; i < T; i++)
            {
                y = y0 + i;
                if(y < h) work_row(s, half, y, rows[i] + 1, w);
                else if(s->transparent) memset(rows[i] + 1, 0, w);
                else memcpy(rows[i] + 1, rows[i - 1] + 1, w);
            }
        }
        if(s->inexact)          /* no es 2x2 exacta: se descarta antes de gastar paleta (el llamador reintenta en completo) */
        {
            for(i = 0; i < T; i++) free(rows[i]);
            free(s->t1); free(s->t2); s->t1 = s->t2 = NULL;
            free(l->cells);
            free(l);
            memcpy(bankused, bank_snap, sizeof(bank_snap));
            return NULL;
        }
        /* bordes izquierdo/derecho y paso a indices del banco */
        for(i = 0; i < T; i++)
        {
            unsigned char *r = rows[i] + 1;
            if(s->transparent) { r[-1] = 0; r[w] = 0; }
            else { r[-1] = r[0]; r[w] = r[w - 1]; }
        }
        for(cx = 0; cx < l->cols; cx++)
        {
            int x0 = cx * C - 1, empty = 1, hasz = 0;
            for(y = 0; y < T; y++)
            {
                unsigned char *r = rows[y] + 1;
                unsigned char *d = tilebuf + y * T;
                for(x = 0; x < T; x++)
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
                    else hasz = 1;
                }
            }
            l->cells[cy * l->cols + cx] = empty ? -1 : store_tile(l->bank, half, !hasz);
        }
    }
    for(i = 0; i < T; i++) free(rows[i]);
    free(s->t1); free(s->t2); s->t1 = s->t2 = NULL;

    l->next = layers;
    layers = l;
    nlayers++;
    return l;
}

void *dc_layer_load(char *filename, int transparent, int neon, int *width, int *height)
{
    rowsrc s;
    dc_layer *l = NULL;
    int pass;
    unsigned char *rep = NULL;
    int kx = 1, ky = 1, rep_ow = 0, rep_oh = 0;

    if(screenformat != PIXEL_32 || pixelformat != PIXEL_x8) return NULL;
    init_once();
    /* pasada 0: modo mitad si el tamano es par (se comprueba el 2x2 mientras se lee); pasada 1: completo */
    for(pass = 0; pass < 2 && !l; pass++)
    {
        s_bitmap *bmp = NULL;
        int half;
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
        {
            /* imagen pequena (menos de dos baldosas de lado): se replica hasta ~248 px para que sus repeticiones en pantalla
               sean pocos quads grandes en vez de cientos de pequenos */
            int ow = s.w, oh = s.h;
            rep = NULL;
            kx = ky = 1;
            if(s.w > 0 && s.h > 0 && (s.w < 124 || s.h < 124))
            {
                kx = s.w < 124 ? 248 / s.w : 1;
                ky = s.h < 124 ? 248 / s.h : 1;
                if(kx < 1) kx = 1;
                if(ky < 1) ky = 1;
                if((kx > 1 || ky > 1) && s.w * kx * s.h * ky <= 128 * 1024 && (rep = malloc(s.w * kx * s.h * ky)) != NULL)
                {
                    int yy, k, W = s.w * kx;
                    for(yy = 0; yy < s.h; yy++)
                    {
                        unsigned char *d = rep + yy * W;
                        next_row(&s, yy, d);
                        for(k = 1; k < kx; k++) memcpy(d + k * s.w, d, s.w);
                    }
                    for(k = 1; k < ky; k++) memcpy(rep + k * s.h * W, rep, s.h * W);
                    s.bmp = rep;
                    s.w = W;
                    s.h *= ky;
                }
                else kx = ky = 1;
            }
            rep_ow = ow; rep_oh = oh;
        }
        half = pass == 0 && !(s.w & 1) && !(s.h & 1) && s.w >= 4 && s.h >= 4;
        if(pass == 1 || !half) pass = 1;            /* sin intento en mitad: esta ya es la pasada completa */
        l = build(&s, neon, half);
        if(l)
        {
            l->ow = rep_ow; l->oh = rep_oh;
            l->kx = kx; l->ky = ky;
        }
        close_src(&s);
        free(rep);
        if(bmp) freebitmap(bmp);
        if(!l && !(half && s.inexact)) break;       /* fallo real (memoria): no se reintenta */
    }
    if(l)
    {
        int fl = (int)strlen(filename);
        strncpy(l->name, filename + (fl > 27 ? fl - 27 : 0), 27);
        l->name[27] = 0;
        if(width) *width = l->ow;       /* el motor trabaja con el tamano original */
        if(height) *height = l->oh;
        printf("[dclayers] %s %dx%d%s -> %d baldosas en total, banco %d (%d colores)\n",
               filename, l->ow, l->oh, l->half ? " MITAD" : "", ntiles, l->bank, bankused[l->bank]);
        if(l->kx > 1 || l->ky > 1) printf("[dclayers]   replicada %dx%d veces (%dx%d px)\n", l->kx, l->ky, l->width, l->height);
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
    return build(&s, 0, 0);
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

static int blend_mode(int alpha);
/* la capa q (con todas sus repeticiones) cubre todo su viewport con baldosas sin ningun texel transparente? (muestras cada 16 px) */
unsigned dc_layers_culled = 0;
static int item_covers(const dc_qitem *q)
{
    const dc_layer *l = q->l;
    int x, y, n = 0, k;
    short col[80];      /* columna de baldosa de cada muestra en x (las divisiones se hacen una vez por columna y por fila:
                           la division entera del SH4 es por software y 2000 por capa y cuadro costaban ~1 ms) */
    if(q->xspan <= 0 || q->yspan <= 0 || l->cell <= 0) return 0;
    /* descarte rapido: el rectangulo total de la capa tiene que contener el viewport */
    if(q->x > q->cx0 || q->y > q->cy0) return 0;
    for(x = q->cx0; x < q->cx1 && n < 80; x += 16)
    {
        int i = (x - q->x) / q->xspan, lx;
        if(i >= q->xrep) return 0;
        lx = x - (q->x + i * q->xspan);
        if(lx >= q->w) return 0;
        col[n++] = (short)(lx / l->cell);
    }
    for(y = q->cy0; y < q->cy1; y += 16)
    {
        int j = (y - q->y) / q->yspan, ly;
        const short *row;
        if(j >= q->yrep) return 0;
        ly = y - (q->y + j * q->yspan);
        if(ly >= q->h) return 0;
        row = &l->cells[(ly / l->cell) * l->cols];
        for(k = 0; k < n; k++)
        {
            int id = row[col[k]];
            if(id < 0 || !tile_op[id]) return 0;
        }
    }
    return 1;
}

void dc_layer_queue(void *handle, int x, int y, int z, int xrep, int yrep, int xspan, int yspan,
                    int alpha, int neon, int vpx, int vpy, int vpw, int vph)
{
    dc_qitem *q;
    int full = 1;
    if(nqueue >= MAX_QUEUE || !dc_layer_is(handle)) return;
    q = &queue[nqueue++];
    q->l = (dc_layer *)handle;
    q->x = x; q->y = y; q->z = z;
    q->xrep = xrep; q->yrep = yrep;
    q->xspan = xspan > 0 ? xspan : q->l->ow;
    q->yspan = yspan > 0 ? yspan : q->l->oh;
    q->alpha = alpha;
    q->neon = neon;
    q->cx0 = vpx; q->cy0 = vpy; q->cx1 = vpx + vpw; q->cy1 = vpy + vph;
    q->w = q->l->ow;
    q->h = q->l->oh;
    /* capa replicada al cargar: si las repeticiones van pegadas (paso = tamano original) se agrupan de kx en kx y el
       recorte se cierra donde acababa la ultima repeticion original; si llevan separacion, solo vale la primera copia */
    if(q->l->kx > 1 && q->xspan == q->l->ow)
    {
        int lim = x + xrep * q->l->ow;
        if(q->cx1 > lim) { q->cx1 = lim; full = 0; }
        q->xrep = (xrep + q->l->kx - 1) / q->l->kx;
        q->xspan = q->l->width;
        q->w = q->l->width;
    }
    if(q->l->ky > 1 && q->yspan == q->l->oh)
    {
        int lim = y + yrep * q->l->oh;
        if(q->cy1 > lim) { q->cy1 = lim; full = 0; }
        q->yrep = (yrep + q->l->ky - 1) / q->l->ky;
        q->yspan = q->l->height;
        q->h = q->l->height;
    }
    q->wmode = dc_lw_mode; q->wamp = dc_lw_amp; q->wtime = dc_lw_time;
    q->wlen = dc_lw_wavelength > 0 ? 256.0f / dc_lw_wavelength : 0;
    if(!q->wamp || q->wlen <= 0) q->wmode = 0;
    q->culled = 0;
    /* una capa normal y opaca que tapa toda la pantalla deja sin ver las anteriores (mismo z o mas atras): no se dibujan.
       Menos relleno (st4a tiene 5-6 capas a pantalla completa) */
    /* OJO: solo si su recorte sigue siendo el viewport entero. Una capa replicada con el recorte cerrado a su ultima
       repeticion (un "empty" de 4x4 en una esquina) "cubria" ese recorte minimo y dejaba sin fondo todo el nivel */
    if(full && !q->wmode && blend_mode(alpha) == 0 && item_covers(q))
    {
        int k;
        for(k = 0; k < nqueue - 1; k++)
            if(queue[k].z <= q->z && !queue[k].culled) { queue[k].culled = 1; dc_layers_culled++; }
    }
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
    case 3:
    case 4:
    case 6: return 1;           /* overlay, hardlight, half */
    default: return 0;          /* 0 y negativos (-1 = sin mezcla: lo que traen los paneles): normal. Antes caia en "mitad"
                                   y TODOS los paneles se dibujaban al 50 % de opacidad */
    }
}

/* Pasada de dibujo (dcsprites.c, listas del PVR): pass_list < 0 = ruta antigua (todo en la lista translucida con
   profundidad "siempre"). Si no: PVR_LIST_OP_POLY (baldosas opacas: sin mezcla, con z), PVR_LIST_PT_POLY (con huecos
   binarios: recorte por alfa) o PVR_LIST_TR_POLY (modos de mezcla, con z y sin escribir). pass_z = profundidad de
   esta capa en el orden de pintado (mas alto = mas cerca). */
static int pass_list = -1;
static float pass_z = 1.0f;
void dc_layers_set_pass(int list, float z)
{
    pass_list = list;
    pass_z = z;
}

/* hi: 0..3 modos de la ruta antigua; 4..7 translucida con profundidad (modo = hi - 4); 8 opaca (OP); 9 recorte (PT) */
static pvr_poly_hdr_t *get_hdr(int a, int bank, int hi)
{
    pvr_poly_cxt_t cxt;
    int mode = hi >= 4 && hi <= 7 ? hi - 4 : (hi < 4 ? hi : 0);
    int list = hi == 8 ? PVR_LIST_OP_POLY : (hi == 9 ? PVR_LIST_PT_POLY : PVR_LIST_TR_POLY);
    if(!hdr_ok[a][bank][hi])
    {
        pvr_poly_cxt_txr(&cxt, list, PVR_TXRFMT_PAL8BPP | PVR_TXRFMT_8BPP_PAL(bank),
                         ATLAS, ATLAS, atlas[a], atlas_kind[a] == 1 ? PVR_FILTER_NONE : PVR_FILTER_BILINEAR);
        if(hi < 4)
        {
            cxt.depth.comparison = PVR_DEPTHCMP_ALWAYS;
            cxt.depth.write = PVR_DEPTHWRITE_DISABLE;
        }
        else if(hi >= 8)
        {
            cxt.depth.comparison = PVR_DEPTHCMP_GREATER;
            cxt.depth.write = PVR_DEPTHWRITE_ENABLE;
        }
        else
        {
            cxt.depth.comparison = PVR_DEPTHCMP_GREATER;
            cxt.depth.write = PVR_DEPTHWRITE_DISABLE;
        }
        cxt.txr.env = PVR_TXRENV_MODULATEALPHA;
        cxt.txr.uv_clamp = PVR_UVCLAMP_UV;
        cxt.gen.culling = PVR_CULLING_NONE;
        if(hi >= 8)
        {
            pvr_poly_compile(&hdrs[a][bank][hi], &cxt);
            hdr_ok[a][bank][hi] = 1;
            return &hdrs[a][bank][hi];
        }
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
        pvr_poly_compile(&hdrs[a][bank][hi], &cxt);
        hdr_ok[a][bank][hi] = 1;
    }
    return &hdrs[a][bank][hi];
}

unsigned dc_layer_area = 0, dc_layer_quads = 0;    /* medida: pixeles y quads de capas por cuadro */
/* Envio directo al TA por las colas de escritura (pvr_dr): el vertice se escribe ya en su destino. Con pvr_prim cada
   vertice se montaba en la pila y se copiaba con una llamada; con 750 baldosas (st7h) eran 4 ms por cuadro. */
static pvr_dr_state_t dr_state;
#define DR_VERT(fl, px, py, pu, pv) do { pvr_vertex_t *_v = pvr_dr_target(dr_state); _v->flags = (fl); _v->x = (px); _v->y = (py); \
        _v->z = pass_z; _v->u = (pu); _v->v = (pv); _v->argb = col; _v->oargb = 0; pvr_dr_commit(_v); } while(0)
static inline void quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint32 col)
{
    dc_layer_quads++;
    dc_layer_area += (unsigned)((x1 - x0) * (y1 - y0));
    DR_VERT(PVR_CMD_VERTEX, x0, y0, u0, v0);
    DR_VERT(PVR_CMD_VERTEX, x1, y0, u1, v0);
    DR_VERT(PVR_CMD_VERTEX, x0, y1, u0, v1);
    DR_VERT(PVR_CMD_VERTEX_EOL, x1, y1, u1, v1);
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
    int rep_ja, rep_jb, rep_ia, rep_ib;
    int cur_a = -1, cur_bank = -1, cur_mode = -1;
    const float inv_atlas = 1.0f / ATLAS;
    /* posicion (bx, by) de cada bloque del atlas (orden de Morton), calculada una vez */
    static unsigned char blk_x[256], blk_y[256];
    static int blk_ok = 0;
    if(!blk_ok)
    {
        int b, k;
        blk_ok = 1;
        for(b = 0; b < 256; b++)
        {
            int bx = 0, by = 0;
            for(k = 0; k < 4; k++)
            {
                by |= ((b >> (2 * k)) & 1) << k;
                bx |= ((b >> (2 * k + 1)) & 1) << k;
            }
            blk_x[b] = (unsigned char)bx;
            blk_y[b] = (unsigned char)by;
        }
    }
    pvr_dr_init(&dr_state);
    for(qi = first; qi <= last; qi++)
    {
        dc_qitem *q = &queue[qi];
        dc_layer *l = q->l;
        int mode, a8, c8;
        uint32 col;
        if(q->culled) continue;
        if(below >= 0 && is_below(q->z) != below) continue;
        {
            /* depuracion: data/dclayn.txt = N: no se dibujan las N primeras capas de la cola; se lista la cola una vez */
            static int skipn = -1, listed = 0;
            if(skipn < 0)
            {
                int h = openpackfile("data/dclayn.txt", packfile), n;
                char b[16];
                skipn = 0;
                if(h >= 0)
                {
                    n = readpackfile(h, b, sizeof(b) - 1);
                    closepackfile(h);
                    b[n > 0 ? n : 0] = 0;
                    skipn = atoi(b);
                    listed = -1;
                }
            }
            if(listed && qi == first)
            {
                /* se vuelve a listar cada vez que cambia el juego de capas (otro nivel), no mas de una vez cada 2 s */
                static unsigned last_sig = 0;
                static int wait = 0;
                unsigned sig = (unsigned)nqueue;
                int k;
                for(k = 0; k < nqueue; k++) sig = sig * 31 + (unsigned)(size_t)queue[k].l + (unsigned)queue[k].alpha * 7 + (unsigned)queue[k].culled;
                if(wait > 0) wait--;
                /* (y en los finales, cada 2 s: sus capas se mueven solas con bgspeed) */
                if((sig != last_sig || (listed < 0 && nqueue > 1 && strstr(queue[1].l->name, "/end/"))) && !wait)
                {
                    last_sig = sig; wait = 120;
                    for(k = 0; k < nqueue; k++)
                        printf("[capa %d] %s alpha %d z %d x %d y %d rep %dx%d paso %dx%d recorte %d,%d-%d,%d %s%s%s\n", k, queue[k].l->name, queue[k].alpha, queue[k].z,
                               queue[k].x, queue[k].y, queue[k].xrep, queue[k].yrep, queue[k].xspan, queue[k].yspan,
                               queue[k].cx0, queue[k].cy0, queue[k].cx1, queue[k].cy1,
                               queue[k].l->half ? "MITAD " : "", queue[k].neon ? "neon " : "", queue[k].culled ? "TAPADA" : "");
                }
            }
            if(qi < skipn) continue;
        }
        {
            /* depuracion: data/dclayskip.txt = mascara de tipos de mezcla (alpha del motor 0..7) que NO se dibujan */
            static int skipmask = -1;
            if(skipmask < 0)
            {
                int h = openpackfile("data/dclayskip.txt", packfile), n;
                char b[16];
                skipmask = 0;
                if(h >= 0)
                {
                    n = readpackfile(h, b, sizeof(b) - 1);
                    closepackfile(h);
                    b[n > 0 ? n : 0] = 0;
                    skipmask = atoi(b);
                }
            }
            if(skipmask && q->alpha >= 0 && q->alpha < 16 && (skipmask & (1 << q->alpha))) continue;
        }
        mode = blend_mode(q->alpha);
        a8 = (mode == 1) ? 128 : 255;
        c8 = (int)(bright * a8);
        if(mode == 2 || mode == 3) c8 = (int)(bright * 255);
        col = ((uint32)a8 << 24) | ((uint32)c8 << 16) | ((uint32)c8 << 8) | (uint32)c8;
        /* solo las repeticiones que pueden caer en el recorte (con una de margen a cada lado; la comprobacion exacta sigue
           dentro): los fondos con xrepeat de miles se recorrian enteros en cada pasada */
        {
            int ja = (q->cy0 - q->h - q->y) / q->yspan - 1, jb = (q->cy1 - q->y) / q->yspan + 1;
            int ia = (q->cx0 - q->w - q->x) / q->xspan - 1, ib = (q->cx1 - q->x) / q->xspan + 1;
            if(ja < 0) ja = 0;
            if(ia < 0) ia = 0;
            if(jb > q->yrep - 1) jb = q->yrep - 1;
            if(ib > q->xrep - 1) ib = q->xrep - 1;
            rep_ja = ja; rep_jb = jb; rep_ia = ia; rep_ib = ib;
        }
        for(j = rep_ja; j <= rep_jb; j++)
        {
            int oy = q->y + j * q->yspan;
            int cy_a, cy_b;
            if(oy >= q->cy1 || oy + q->h <= q->cy0) continue;
            cy_a = (q->cy0 - oy) / l->cell; if(cy_a < 0) cy_a = 0;
            cy_b = (q->cy1 - 1 - oy) / l->cell; if(cy_b >= l->rows) cy_b = l->rows - 1;
            for(i = rep_ia; i <= rep_ib; i++)
            {
                int ox = q->x + i * q->xspan;
                int cx_a, cx_b;
                if(ox >= q->cx1 || ox + q->w <= q->cx0) continue;
                cx_a = (q->cx0 - ox) / l->cell; if(cx_a < 0) cx_a = 0;
                cx_b = (q->cx1 - 1 - ox) / l->cell; if(cx_b >= l->cols) cx_b = l->cols - 1;
                for(cy = cy_a; cy <= cy_b; cy++)
                {
                    for(cx = cx_a; cx <= cx_b; cx++)
                    {
                        int id = l->cells[cy * l->cols + cx];
                        int a, blk, bx, by, T = l->half ? TILE_H : TILE, hi;
                        float gx0, gy0, gx1, gy1, tu, tv, tk = l->half ? 0.5f : 1.0f;
                        if(id < 0) continue;
                        /* lista de esta baldosa: opaca -> OP, huecos -> PT (solo con mezcla normal), el resto TR */
                        if(pass_list < 0) hi = mode;
                        else
                        {
                            int tl = (mode == 0 && tile_op[id]) ? PVR_LIST_OP_POLY : PVR_LIST_TR_POLY;
                            if(tl != pass_list) continue;
                            hi = tl == PVR_LIST_OP_POLY ? 8 : (tl == PVR_LIST_PT_POLY ? 9 : 4 + mode);
                        }
                        /* zona util de la baldosa en coordenadas de juego */
                        gx0 = ox + cx * l->cell;
                        gy0 = oy + cy * l->cell;
                        gx1 = gx0 + l->cell; if(gx1 > ox + q->w) gx1 = ox + q->w;
                        gy1 = gy0 + l->cell; if(gy1 > oy + q->h) gy1 = oy + q->h;
                        /* posicion de la baldosa en el atlas */
                        a = id >> 8;
                        blk = id & 255;
                        if(!l->half) blk &= 63;      /* baldosas de 64: 3 bits por eje, como antes */
                        bx = blk_x[blk];
                        by = blk_y[blk];
                        tu = bx * T + 1 - gx0 * tk;   /* u_texel = tu + gx * tk */
                        tv = by * T + 1 - gy0 * tk;
                        /* recorte al viewport */
                        {
                            float x0 = gx0, y0 = gy0, x1 = gx1, y1 = gy1;
                            if(x0 < q->cx0) x0 = q->cx0;
                            if(y0 < q->cy0) y0 = q->cy0;
                            if(x1 > q->cx1) x1 = q->cx1;
                            if(y1 > q->cy1) y1 = q->cy1;
                            if(x1 <= x0 || y1 <= y0) continue;
                            if(a != cur_a || l->bank != cur_bank || hi != cur_mode)
                            {
                                pvr_prim(get_hdr(a, l->bank, hi), sizeof(pvr_poly_hdr_t));
                                cur_a = a; cur_bank = l->bank; cur_mode = hi;
                            }
                            if(q->wmode)
                            {
                                /* agua: gfx_draw_water desplaza cada linea de la capa en x segun un seno. Se dibuja la baldosa en
                                   tiras de 'strip' lineas, cada una con el desplazamiento de su primera linea */
                                extern float _sinfactors[256];
                                float wavel = 256.0f / q->wlen;     /* lineas por ciclo */
                                /* tiras anchas: cada tira es un quad por baldosa (st3b llegaba a 2900 quads/cuadro y 12 ms de envio al PVR);
                                   con amplitudes de 1-2 px el escalon entre tiras apenas se nota */
                                int strip = wavel >= 64.0f ? 16 : 8;
                                int s0 = q->wtime % 256, u, yy;
                                if(s0 < 0) s0 += 256;
                                u = q->wmode == 1 ? (int)(_sinfactors[s0] * q->wamp + 0.5f) : q->wamp;
                                for(yy = (int)y0; yy < (int)y1; yy += strip)
                                {
                                    int ye = yy + strip < (int)y1 ? yy + strip : (int)y1, r = yy - oy, sh;
                                    sh = (int)(_sinfactors[(int)(s0 + r * q->wlen) % 256] * q->wamp + 0.5f) - u;
                                    quad(sx0 + (x0 + sh) * scale, sy0 + yy * scale, sx0 + (x1 + sh) * scale, sy0 + ye * scale,
                                         (tu + x0 * tk) * inv_atlas, (tv + yy * tk) * inv_atlas, (tu + x1 * tk) * inv_atlas, (tv + ye * tk) * inv_atlas, col);
                                }
                                continue;
                            }
                            quad(sx0 + x0 * scale, sy0 + y0 * scale, sx0 + x1 * scale, sy0 + y1 * scale,
                                 (tu + x0 * tk) * inv_atlas, (tv + y0 * tk) * inv_atlas, (tu + x1 * tk) * inv_atlas, (tv + y1 * tk) * inv_atlas, col);
                        }
                    }
                }
            }
        }
    }
}
