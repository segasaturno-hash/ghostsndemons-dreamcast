/*
 * Dreamcast: la cola de sprites del motor (spriteq) se dibuja con el PVR (ver dcsprites.h).
 */
#include <kos.h>
#include <malloc.h>
#include <math.h>
#include <dc/pvr.h>
#include "openbor.h"
#include "dclayers.h"
#include "dcsprites.h"

#ifndef M_PI
#define M_PI 3.14159265358979f
#endif

extern s_videomodes videomodes;
int dc_spr_capture = 0;
int dc_overlay_dirty = 1;
int dc_trz = 0;                 /* trazas de dibujo (se activa con data/dcdebug.txt, desde openbor.c) */

/* ------------------------------------------------------------------ cache de texturas */

#define CACHE_SIZE  1024            /* entradas (potencia de 2) */
#define VRAM_KEEP   (192 * 1024)    /* VRAM que no tocamos nunca */

typedef struct tex_entry
{
    const void *key;                /* sprite o pantalla */
    const void *pal;                /* paleta usada (NULL = silueta blanca) */
    unsigned sig;                   /* firma del contenido (por si se reutiliza el puntero) */
    pvr_ptr_t tex;
    int tw, th, w, h;
    int bytes;
    unsigned last;                  /* ultimo cuadro en que se uso */
    int used;
    int fmt, half;                  /* sprites nativos: 0 ARGB1555, 1 PAL4, 2 PAL8, 3 VQ; mitad = dibujar a x2 */
    float u0, v0;                   /* origen en la pagina */
} tex_entry;

static tex_entry cache[CACHE_SIZE];
static int cache_bytes = 0, cache_count = 0;
static unsigned frame_no = 1;

/* contadores del cuadro (se vuelcan al pausar o al cargar un nivel, nunca durante la accion) */
typedef struct
{
    unsigned nat, conv, conv_us, conv_kb, scr_conv, scr_us, fb_nomap, fb_fill8, fb_over, writes, wait_us, entries;
    unsigned late, late_us;             /* sprites vacios descodificados tarde para la ruta antigua */
    unsigned soft;                      /* sprites dibujados por software (agua, mascara) */
    unsigned polys, area, layers;       /* quads de sprites, su area en pixeles de pantalla, capas dibujadas */
} frame_ctr;
static frame_ctr fc;
static int warned = 0;

static int pow2(int v)
{
    int p = 8;
    while(p < v) p <<= 1;
    return p;
}

static void pool_free(pvr_ptr_t p);
static void entry_free(tex_entry *e)
{
    if(e->used && e->tex) pool_free(e->tex);
    cache_bytes -= e->used ? e->bytes : 0;
    if(e->used) cache_count--;
    memset(e, 0, sizeof(*e));
    e->key = (const void *)1;       /* lapida: la cadena de la tabla sigue */
}

void dc_spr_flush_cache(void)
{
    int i;
    for(i = 0; i < CACHE_SIZE; i++)
        if(cache[i].used) entry_free(&cache[i]);
    memset(cache, 0, sizeof(cache));
    dc_spr_invalidate();
}

/* libera la textura menos usada que no se haya usado en este cuadro; 0 si no hay */
static int evict_one(void)
{
    int i, best = -1;
    for(i = 0; i < CACHE_SIZE; i++)
    {
        if(!cache[i].used || cache[i].last == frame_no) continue;
        if(best < 0 || cache[i].last < cache[best].last) best = i;
    }
    if(best < 0) return 0;
    entry_free(&cache[best]);
    return 1;
}

/* VRAM de sprites: un bloque fijo de 1 MB repartido con un buddy (las texturas son potencias de 2),
   sin pedir y soltar al gestor de KOS (se fragmentaba y fallaba con "out of PVR memory") */
#define POOL_ORDER  20                  /* 1 MB */
#define MIN_ORDER   8                   /* bloques de 256 bytes como minimo */
#define NORDERS     (POOL_ORDER - MIN_ORDER + 1)
#define NBLOCKS     (1 << (POOL_ORDER - MIN_ORDER))
static unsigned char *pool = NULL;
/* bit libre por orden: en el orden o, el bit (idx >> o) indica que el bloque idx (en unidades de
   256 bytes, multiplo de 2^o) esta libre */
static unsigned int fbits[NORDERS][NBLOCKS / 32];
static unsigned char blkorder[NBLOCKS]; /* orden+1 si el bloque empieza ahi y esta ocupado */

#define FB_TEST(o, i) (fbits[o][((i) >> (o)) >> 5] & (1u << ((((i) >> (o))) & 31)))
#define FB_SET(o, i)  (fbits[o][((i) >> (o)) >> 5] |= (1u << ((((i) >> (o))) & 31)))
#define FB_CLR(o, i)  (fbits[o][((i) >> (o)) >> 5] &= ~(1u << ((((i) >> (o))) & 31)))

static void pool_init(void)
{
    if(pool) return;
    pool = (unsigned char *)pvr_mem_malloc(1 << POOL_ORDER);
    if(!pool) { printf("[dcsprites] sin VRAM para la cache de sprites\n"); return; }
    memset(fbits, 0, sizeof(fbits));
    memset(blkorder, 0, sizeof(blkorder));
    FB_SET(NORDERS - 1, 0);
}

/* primer bloque libre del orden o, o -1 */
static int find_free(int o)
{
    int w, words = ((NBLOCKS >> o) + 31) >> 5;
    for(w = 0; w < words; w++)
    {
        unsigned int v = fbits[o][w];
        if(v)
        {
            int b = 0;
            while(!(v & 1)) { v >>= 1; b++; }
            return ((w << 5) + b) << o;
        }
    }
    return -1;
}

static pvr_ptr_t pool_alloc_try(int bytes)
{
    int o = 0, k, idx = -1;
    while((1 << (o + MIN_ORDER)) < bytes) o++;
    if(o >= NORDERS) return NULL;
    for(k = o; k < NORDERS; k++)
        if((idx = find_free(k)) >= 0) break;
    if(k >= NORDERS) return NULL;
    FB_CLR(k, idx);
    while(k > o)                        /* partir: la mitad alta queda libre */
    {
        k--;
        FB_SET(k, idx + (1 << k));
    }
    blkorder[idx] = (unsigned char)(o + 1);
    return (pvr_ptr_t)(pool + ((size_t)idx << MIN_ORDER));
}

static void pool_free(pvr_ptr_t p)
{
    int idx, o, buddy;
    if(!pool || !p) return;
    idx = (int)(((unsigned char *)p - pool) >> MIN_ORDER);
    if(idx < 0 || idx >= NBLOCKS || !blkorder[idx]) return;
    o = blkorder[idx] - 1;
    blkorder[idx] = 0;
    while(o < NORDERS - 1)              /* juntar con su pareja si esta libre */
    {
        buddy = idx ^ (1 << o);
        if(!FB_TEST(o, buddy)) break;
        FB_CLR(o, buddy);
        idx &= ~(1 << o);
        o++;
    }
    FB_SET(o, idx);
}

static pvr_ptr_t vram_alloc(int bytes)
{
    pvr_ptr_t p;
    pool_init();
    if(!pool) return NULL;
    for(;;)
    {
        p = pool_alloc_try(bytes);
        if(p) return p;
        if(!evict_one()) return NULL;
    }
}

static unsigned hash_key(const void *k, const void *p)
{
    unsigned h = (unsigned)(size_t)k * 2654435761u ^ (unsigned)(size_t)p * 40503u;
    return (h >> 7) & (CACHE_SIZE - 1);
}

static tex_entry *find_entry(const void *k, const void *p, unsigned sig, int *slot_out)
{
    int i, s = hash_key(k, p), free_slot = -1;
    for(i = 0; i < CACHE_SIZE; i++)
    {
        tex_entry *e = &cache[(s + i) & (CACHE_SIZE - 1)];
        if(!e->used)
        {
            if(free_slot < 0) free_slot = (s + i) & (CACHE_SIZE - 1);
            if(!e->key) break;      /* hueco nunca usado: fin de la cadena */
            continue;
        }
        if(e->key == k && e->pal == p)
        {
            if(e->sig == sig) return e;
            entry_free(e);          /* mismo puntero, otro contenido */
            if(free_slot < 0) free_slot = (s + i) & (CACHE_SIZE - 1);
            break;
        }
    }
    *slot_out = free_slot;
    return NULL;
}

static unsigned short c32_to_1555(unsigned c)
{
    return (unsigned short)(0x8000 | ((c & 0xF8) << 7) | ((c >> 6) & 0x03E0) | ((c >> 19) & 0x1F));
}

/* 16 KB (antes 128 KB fijos): con los sprites nativos la conversion antigua es rara; lo mayor va a memalign */
static unsigned short convbuf_small[8 * 1024] __attribute__((aligned(32)));

static unsigned short *conv_buffer(int n)
{
    if(n <= (int)(sizeof(convbuf_small) / 2)) return convbuf_small;
    return memalign(32, n * 2);
}

static void conv_done(unsigned short *b)
{
    if(b != convbuf_small) free(b);
}

static unsigned sprite_sig(s_sprite *s)
{
    /* sin el pivote: spriteq lo reescribe en cada dibujo (un fichero compartido por fotogramas con pivotes
       distintos) y la textura no depende de el. Con el pivote dentro, el sprite dejaba de reconocerse como
       nativo (Arthur quieto invisible) y la cache antigua reconvertia la textura una y otra vez. */
    unsigned h = (unsigned)s->width * 31u + (unsigned)s->height * 131u;
    const unsigned char *d = (const unsigned char *)s->data;
    int i, n = s->height > 0 ? 16 : 0;
    for(i = 0; i < n; i++) h = h * 33u + d[i];
    return h;
}

/* textura de un sprite RLE con una paleta (fill: silueta blanca para colorear con el vertice) */
#define FILL_KEY ((const unsigned *)2)
static tex_entry *sprite_texture(s_sprite *s, const unsigned *pal, int fill)
{
    int slot, w = s->width, h = s->height, tw, th, y;
    unsigned sig;
    uint64 t0;
    tex_entry *e;
    unsigned short *buf, pal16[256];
    const void *pk = fill ? (const void *)FILL_KEY : (const void *)pal;
    if(w <= 0 || h <= 0 || w > 1024 || h > 1024) return NULL;
    sig = sprite_sig(s);
    e = find_entry(s, pk, sig, &slot);
    if(e)
    {
        e->last = frame_no;
        return e;
    }
    if(slot < 0) { evict_one(); find_entry(s, pk, sig, &slot); if(slot < 0) return NULL; }
    t0 = timer_us_gettime64();
    tw = pow2(w);
    th = pow2(h);
    if(tw < 16) tw = 16;           /* fila de 32 bytes para la subida por SQ */
    for(y = 0; y < 256; y++) pal16[y] = fill ? 0xFFFF : (pal ? c32_to_1555(pal[y]) : (unsigned short)(0x8000 | (y >> 3) * 0x421));
    pal16[0] = 0;
    buf = conv_buffer(tw * h);
    if(!buf) return NULL;
    memset(buf, 0, tw * h * 2);
    {
        int *linetab = (int *)s->data;
        for(y = 0; y < h; y++)
        {
            unsigned char *data = ((unsigned char *)(linetab + y)) + linetab[y];
            unsigned short *d = buf + y * tw;
            int x = 0;
            for(;;)
            {
                int clear = *data++, vis;
                if(clear == 0xFF) break;
                x += clear;
                vis = *data++;
                while(vis-- > 0 && x < w)
                {
                    d[x++] = pal16[*data++];
                }
                if(vis > 0) data += vis;
            }
        }
    }
    e = &cache[slot];
    e->tex = vram_alloc(tw * th * 2);
    if(!e->tex)
    {
        conv_done(buf);
        memset(e, 0, sizeof(*e));
        if(!warned) { printf("[dcsprites] VRAM llena para sprites\n"); warned = 1; }
        return NULL;
    }
    pvr_txr_load(buf, e->tex, tw * h * 2);
    conv_done(buf);
    e->key = s; e->pal = pk; e->sig = sig;
    e->tw = tw; e->th = th; e->w = w; e->h = h;
    e->bytes = tw * th * 2; e->last = frame_no; e->used = 1;
    cache_bytes += e->bytes; cache_count++;
    fc.conv++;
    fc.conv_us += (unsigned)(timer_us_gettime64() - t0);
    fc.conv_kb += (tw * h * 2) / 1024;
    return e;
}

/* sprites mas altos que la textura maxima del PVR (el rollo de creditos de end3, 416 x ~3000): se trocean en tiras de
   BAND_H filas y cada tira es una textura normal de la cache, creada la primera vez que entra en pantalla (las que
   salen las suelta la cache cuando hace falta sitio). Antes iban por software a pantalla completa (~24 fps). */
#define BAND_H 256
static tex_entry *band_texture(s_sprite *s, const unsigned *pal, int band)
{
    int slot, w = s->width, y0 = band * BAND_H, bh = s->height - y0, tw, th, y;
    unsigned sig;
    tex_entry *e;
    unsigned short *buf, pal16[256];
    const void *key = (const void *)((const char *)s + 4 + band);   /* dentro del propio sprite: no choca con otro */
    if(bh > BAND_H) bh = BAND_H;
    if(w <= 0 || bh <= 0 || w > 1024 || band > 250) return NULL;
    sig = sprite_sig(s) + (unsigned)band * 7919u;
    e = find_entry(key, pal, sig, &slot);
    if(e)
    {
        e->last = frame_no;
        return e;
    }
    if(slot < 0) { evict_one(); find_entry(key, pal, sig, &slot); if(slot < 0) return NULL; }
    tw = pow2(w);
    th = pow2(bh);
    if(tw < 16) tw = 16;
    for(y = 0; y < 256; y++) pal16[y] = pal ? c32_to_1555(pal[y]) : (unsigned short)(0x8000 | (y >> 3) * 0x421);
    pal16[0] = 0;
    buf = conv_buffer(tw * bh);
    if(!buf) return NULL;
    memset(buf, 0, tw * bh * 2);
    {
        int *linetab = (int *)s->data;
        for(y = 0; y < bh; y++)
        {
            unsigned char *data = ((unsigned char *)(linetab + y0 + y)) + linetab[y0 + y];
            unsigned short *d = buf + y * tw;
            int x = 0;
            for(;;)
            {
                int clear = *data++, vis;
                if(clear == 0xFF) break;
                x += clear;
                vis = *data++;
                while(vis-- > 0 && x < w)
                {
                    d[x++] = pal16[*data++];
                }
                if(vis > 0) data += vis;
            }
        }
    }
    e = &cache[slot];
    e->tex = vram_alloc(tw * th * 2);
    if(!e->tex)
    {
        conv_done(buf);
        memset(e, 0, sizeof(*e));
        return NULL;
    }
    pvr_txr_load(buf, e->tex, tw * bh * 2);
    conv_done(buf);
    e->key = key; e->pal = pal; e->sig = sig;
    e->tw = tw; e->th = th; e->w = w; e->h = bh;
    e->bytes = tw * th * 2; e->last = frame_no; e->used = 1;
    cache_bytes += e->bytes; cache_count++;
    fc.conv++;
    fc.conv_kb += (tw * bh * 2) / 1024;
    return e;
}

/* ------------------------------------------------------------------ prototipo: sprites nativos del PVR
   Preparados en PC (tools/preptex.py) en el formato final: ARGB1555, PAL4, PAL8 o VQ por paginas, a tamano
   completo o a la mitad (arte duplicado 2x; se dibuja a x2 con el mismo tamano, pivote y recorte).
   La consola solo lee, sube a VRAM y dibuja. 'data/dcprep.txt': modo formato mitad filtro / pal / imagenes.
   modo 0: solo ruta antigua; 1: subida en el primer dibujado; 2: subida al cargar.
   Al cargar se reconstruye la textura preparada a tamano completo y se compara con la conversion antigua. */
#define PREP_MAX 8
#define PREP_BANK8 3                    /* PAL8: entradas 768..1023 (dclayers usa los bancos 0..2) */
#define PREP_BANK4 48                   /* PAL4: entradas 768..783 */
typedef struct
{
    const void *spr;
    unsigned sig;
    char name[40];
    int fmt, half, w, h, tw, th, bytes, u0, v0;
    unsigned short col[256];            /* color por indice original (0x7FFF = no se usa) */
    unsigned char *ram;                 /* datos preparados aun en RAM */
    tex_entry te;
    const void *okpal, *badpal;
    int verify, diffs, alpha_diffs;
    unsigned read_us, conv_us, upload_us, first_us, first_frame, fallbacks, vram_real;
} prep_t;
static prep_t preps[PREP_MAX];
static int nprep = 0;
int dc_prep_mode = -1, dc_prep_fmt = 0, dc_prep_half = 0, dc_prep_point = 0;
char dc_prep_pal[128];
char dc_prep_imgs[PREP_MAX][96];
int dc_prep_nimgs = 0;
int dc_prep_force_old = 0;              /* banco de pruebas: dibujar por la ruta antigua */
static unsigned short prep_hwpal[256];
/* pagina VQ compartida */
static unsigned char *page_ram = NULL;
static pvr_ptr_t page_tex = NULL;
static int page_n = 0, page_bytes = 0;
static unsigned page_read_us = 0, page_upload_us = 0, page_vram_real = 0;

static int prep_morton(int x, int y)
{
    int v = 0, i;
    for(i = 0; i < 11; i++) v |= ((y >> i) & 1) << (2 * i) | ((x >> i) & 1) << (2 * i + 1);
    return v;
}
static int prep_twidx(int x, int y, int w, int h)
{
    if(w > h) return (x / h) * h * h + prep_morton(x % h, y);
    if(h > w) return (y / w) * w * w + prep_morton(x, y % w);
    return prep_morton(x, y);
}

void dc_prep_config(void)
{
    char buf[4096], *p, *e;
    int h, n;
    if(dc_prep_mode >= 0) return;
    dc_prep_mode = 0;
    h = openpackfile("data/dcprep.txt", packfile);
    if(h < 0) { dc_prep_mode = -2; return; }
    n = readpackfile(h, buf, sizeof(buf) - 1);
    closepackfile(h);
    if(n <= 0) { dc_prep_mode = -2; return; }
    buf[n] = 0;
    sscanf(buf, "%d %d %d %d", &dc_prep_mode, &dc_prep_fmt, &dc_prep_half, &dc_prep_point);
    p = strchr(buf, '\n');
    while(p && *p)
    {
        while(*p == '\n' || *p == '\r') p++;
        e = p + strcspn(p, "\r\n");
        if(e > p)
        {
            if(!strncmp(p, "pal ", 4)) snprintf(dc_prep_pal, sizeof(dc_prep_pal), "%.*s", (int)(e - p - 4), p + 4);
            else if(dc_prep_nimgs < PREP_MAX) snprintf(dc_prep_imgs[dc_prep_nimgs++], 96, "%.*s", (int)(e - p), p);
        }
        p = e;
    }
    printf("[prep] modo %d formato %d mitad %d filtro %s, %d imagenes, paleta %s\n", dc_prep_mode, dc_prep_fmt,
           dc_prep_half, dc_prep_point ? "punto" : "bilineal", dc_prep_nimgs, dc_prep_pal);
}

static pvr_ptr_t prep_alloc(int bytes, unsigned *real)
{
    unsigned a = pvr_mem_available();
    pvr_ptr_t p = pvr_mem_malloc(bytes);
    *real = a - pvr_mem_available();
    return p;
}

static void page_upload(void)
{
    uint64 t0;
    if(page_tex || !page_ram) return;
    t0 = timer_us_gettime64();
    page_tex = prep_alloc(page_bytes, &page_vram_real);
    if(page_tex) pvr_txr_load(page_ram, page_tex, page_bytes);
    page_upload_us = (unsigned)(timer_us_gettime64() - t0);
}

static void page_load(void)
{
    unsigned char hdr[12];
    int h;
    uint64 t0 = timer_us_gettime64();
    if(page_ram || page_tex) return;
    h = openpackfile("data/dcprep/page0.dcv", packfile);
    if(h < 0) return;
    if(readpackfile(h, hdr, 12) == 12 && !memcmp(hdr, "DCV1", 4))
    {
        page_n = hdr[4] | hdr[5] << 8;
        page_bytes = hdr[8] | hdr[9] << 8 | hdr[10] << 16 | hdr[11] << 24;
        page_ram = memalign(32, page_bytes);
        if(page_ram && readpackfile(h, page_ram, page_bytes) != page_bytes) { free(page_ram); page_ram = NULL; }
    }
    closepackfile(h);
    page_read_us = (unsigned)(timer_us_gettime64() - t0);
}

static void prep_upload(prep_t *p)
{
    uint64 t0 = timer_us_gettime64();
    if(p->fmt == 3)
    {
        page_upload();
        p->te.tex = page_tex;
    }
    else
    {
        /* ARGB1555 no entrelazada: se suben h filas pero la textura ocupa th (como la ruta antigua) */
        p->te.tex = prep_alloc(p->fmt == 0 ? p->tw * p->th * 2 : p->bytes, &p->vram_real);
        if(p->te.tex) pvr_txr_load(p->ram, p->te.tex, p->bytes);
        free(p->ram);
        p->ram = NULL;
    }
    p->upload_us = (unsigned)(timer_us_gettime64() - t0);
    if(!p->te.tex) return;
    p->te.tw = p->tw; p->te.th = p->th; p->te.w = p->w; p->te.h = p->h;
    p->te.bytes = p->bytes; p->te.used = 1; p->te.key = p->spr;
    p->te.fmt = p->fmt; p->te.half = p->half;
    p->te.u0 = (float)p->u0 / p->tw; p->te.v0 = (float)p->v0 / p->th;
}

/* texel preparado (x, y a la resolucion guardada) como ARGB1555, solo para verificar */
static unsigned short prep_texel(prep_t *p, int x, int y)
{
    int n;
    switch(p->fmt)
    {
    case 0: return ((unsigned short *)p->ram)[y * p->tw + x];
    case 1: n = prep_twidx(x, y, p->tw, p->th); return prep_hwpal[(p->ram[n >> 1] >> (4 * (n & 1))) & 15];
    case 2: return prep_hwpal[p->ram[prep_twidx(x, y, p->tw, p->th)]];
    default:
        {
            int X = p->u0 + x, Y = p->v0 + y;
            int ci = page_ram[2048 + prep_morton(X >> 1, Y >> 1)];
            return ((unsigned short *)page_ram)[ci * 4 + ((X & 1) << 1) + (Y & 1)];
        }
    }
}

void dc_prep_attach(const char *filename, s_sprite *s, int clipl, int clipt, int srcw, int srch)
{
    char name[160];
    unsigned char hdr[30];
    int h, i, x, y;
    prep_t *p;
    uint64 t0;
    dc_prep_config();
    if(dc_prep_mode < 0 || nprep >= PREP_MAX || !s || s->width <= 0) return;
    snprintf(name, sizeof(name), "%s.dct", filename);
    t0 = timer_us_gettime64();
    h = openpackfile(name, packfile);
    if(h < 0) return;
    p = &preps[nprep];
    memset(p, 0, sizeof(*p));
    if(readpackfile(h, hdr, 30) != 30 || memcmp(hdr, "DCT2", 4)) { closepackfile(h); return; }
    p->fmt = hdr[4] & 15; p->half = (hdr[4] & 0x10) != 0;
    p->w = hdr[6] | hdr[7] << 8; p->h = hdr[8] | hdr[9] << 8;
    p->tw = hdr[10] | hdr[11] << 8; p->th = hdr[12] | hdr[13] << 8;
    p->bytes = hdr[22] | hdr[23] << 8 | hdr[24] << 16 | hdr[25] << 24;
    p->u0 = hdr[26] | hdr[27] << 8; p->v0 = hdr[28] | hdr[29] << 8;
    readpackfile(h, p->col, 512);
    readpackfile(h, prep_hwpal, 512);
    if(p->bytes)
    {
        p->ram = memalign(32, p->bytes);
        if(!p->ram || readpackfile(h, p->ram, p->bytes) != p->bytes) { closepackfile(h); free(p->ram); return; }
    }
    closepackfile(h);
    p->read_us = (unsigned)(timer_us_gettime64() - t0);
    if(p->fmt == 3)
    {
        page_load();
        if(!page_ram && !page_tex) return;
        p->bytes = page_bytes;
    }
    if(p->fmt == 1 || p->fmt == 2)          /* paleta del banco reservado (una vez) */
    {
        int base = p->fmt == 2 ? PREP_BANK8 * 256 : PREP_BANK4 * 16, n = p->fmt == 2 ? 256 : 16;
        for(i = 0; i < n; i++) pvr_set_pal_entry(base + i, prep_hwpal[i]);
    }
    p->spr = s;
    p->sig = sprite_sig(s);
    snprintf(p->name, sizeof(p->name), "%s", filename + (strlen(filename) > 39 ? strlen(filename) - 39 : 0));
    /* recorte y tamano originales deben coincidir con los del motor */
    /* (srcw/srch del motor son el tamano ya recortado: se compara el recorte y el tamano del sprite) */
    (void)srcw; (void)srch;
    p->verify = ((short)(hdr[14] | hdr[15] << 8) == clipl && (short)(hdr[16] | hdr[17] << 8) == clipt &&
                 (p->half ? ((s->width + (clipl & 1) + 1) / 2 == p->w && (s->height + (clipt & 1) + 1) / 2 == p->h)
                          : (s->width == p->w && s->height == p->h)));
    if(!p->verify)
        printf("[prep] %s: recorte/tamano no coinciden (dct %d,%d %dx%d; motor %d,%d %dx%d)\n", filename,
               (short)(hdr[14] | hdr[15] << 8), (short)(hdr[16] | hdr[17] << 8), p->w, p->h, clipl, clipt, s->width, s->height);
    /* conversion antigua con la paleta del propio sprite, y comparacion a tamano completo */
    {
        int ow = s->width, oh = s->height, otw = pow2(ow) < 16 ? 16 : pow2(ow);
        unsigned short pal16[256], *buf = memalign(32, otw * oh * 2);
        int ox = p->half ? (clipl & 1) : 0, oy = p->half ? (clipt & 1) : 0;
        t0 = timer_us_gettime64();
        /* colores de la paleta de DIBUJO (la del modelo, que el dibujo comprueba que coincide);
           asi se verifica indice -> texel: forma, transparencia, entrelazado y reduccion */
        for(i = 0; i < 256; i++) pal16[i] = p->col[i] == 0x7FFF ? 0x7FFF : p->col[i];
        pal16[0] = 0;
        if(buf)
        {
            int *linetab = (int *)s->data;
            memset(buf, 0, otw * oh * 2);
            for(y = 0; y < oh; y++)
            {
                unsigned char *data = ((unsigned char *)(linetab + y)) + linetab[y];
                unsigned short *d = buf + y * otw;
                x = 0;
                for(;;)
                {
                    int clear = *data++, vis;
                    if(clear == 0xFF) break;
                    x += clear;
                    vis = *data++;
                    while(vis-- > 0 && x < ow) d[x++] = pal16[*data++];
                    if(vis > 0) data += vis;
                }
            }
        }
        p->conv_us = (unsigned)(timer_us_gettime64() - t0);
        if(!buf) p->verify = 0;
        else
        {
            for(y = 0; y < oh; y++)
                for(x = 0; x < ow; x++)
                {
                    unsigned short a = buf[y * otw + x];
                    unsigned short b = p->half ? prep_texel(p, (x + ox) >> 1, (y + oy) >> 1) : prep_texel(p, x, y);
                    if(a != b)
                    {
                        p->diffs++;
                        if((a >> 15) != (b >> 15)) p->alpha_diffs++;
                    }
                }
            free(buf);
        }
    }
    nprep++;
    if(dc_prep_mode == 2) prep_upload(p);
}

static prep_t *prep_find(const void *s)
{
    int i;
    for(i = 0; i < nprep; i++) if(preps[i].spr == s) return &preps[i];
    return NULL;
}

/* textura preparada si la paleta de dibujo da los mismos colores en los indices usados; NULL = ruta antigua */
static tex_entry *prep_texture(prep_t *p, s_sprite *s, const unsigned *pal, int fill)
{
    int i;
    if(dc_prep_mode <= 0 || dc_prep_force_old || fill || !p->verify || p->diffs) return NULL;
    if(pal != p->okpal)
    {
        if(pal == p->badpal) { p->fallbacks++; return NULL; }
        if(sprite_sig(s) != p->sig) return NULL;
        for(i = 1; i < 256; i++)
            if(p->col[i] != 0x7FFF &&
               (pal ? c32_to_1555(pal[i]) : (unsigned short)(0x8000 | (i >> 3) * 0x421)) != p->col[i]) break;
        if(i < 256) { p->badpal = pal; p->fallbacks++; return NULL; }
        p->okpal = pal;
    }
    if(!p->te.used) prep_upload(p);
    return p->te.used ? &p->te : NULL;
}

void dc_prep_release_ram(void)
{
    int i;
    for(i = 0; i < nprep; i++) if(preps[i].te.used && preps[i].ram) { free(preps[i].ram); preps[i].ram = NULL; }
    if(page_tex && page_ram) { free(page_ram); page_ram = NULL; }
}

void dc_prep_dump(void)
{
    int i, ram = 0, vram = 0, vreal = 0, data = 0;
    static const char *fn[] = { "ARGB1555", "PAL4", "PAL8", "VQ" };
    if(!nprep) return;
    printf("== sprites nativos: modo %d (0 antigua, 1 subida al primer dibujado, 2 subida al cargar), %s%s, filtro %s\n",
           dc_prep_mode, fn[dc_prep_fmt & 3], dc_prep_half ? " a la mitad" : "", dc_prep_point ? "punto" : "bilineal");
    printf("   imagen                         w x h  textura  verif difs(alfa) leer us conv.antigua us subir us otras paletas\n");
    for(i = 0; i < nprep; i++)
    {
        prep_t *p = &preps[i];
        printf("   %-30s %3dx%-3d %4dx%-4d %-4s %4d(%d) %7u %12u %8u %u\n", p->name, p->w, p->h, p->tw, p->th,
               p->verify && !p->diffs ? "ok" : "MAL", p->diffs, p->alpha_diffs, p->read_us, p->conv_us,
               p->upload_us, p->fallbacks);
        if(p->ram) ram += p->bytes;
        if(p->fmt != 3) { data += p->bytes; if(p->te.used) { vram += p->bytes; vreal += p->vram_real; } }
    }
    if(dc_prep_fmt == 3)
    {
        data += page_bytes;
        if(page_tex) { vram += page_bytes; vreal += page_vram_real; }
        if(page_ram) ram += page_bytes;
        printf("   pagina VQ %dx%d: %d bytes, leer %u us, subir %u us\n", page_n, page_n, page_bytes, page_read_us, page_upload_us);
    }
    printf("   datos preparados %d bytes; VRAM pedida %d, reservada de verdad %d; RAM aun retenida %d\n", data, vram, vreal, ram);
}
/* ------------------------------------------------------------------ fase 1: sprites nativos residentes
   data/dcspr.bin (tools/dcsprpak.py): paginas PAL4/PAL8 entrelazadas con todos los fotogramas de los
   modelos posibles del nivel, subidas a VRAM una vez y residentes. data/dcnative.txt: 1 nativo, 0 antiguo.
   Paletas: el banco se elige en cada poligono. En cada cuadro se asignan bancos (16 entradas PAL4, 256 PAL8)
   a las paletas EFECTIVAS que se dibujan; un banco con el mismo contenido se comparte y se conserva entre
   cuadros; las escrituras se aplican antes de enviar la escena y tras pvr_wait_render_done. Si no hay
   banco libre, el sprite va por la ruta antigua (contado). */
typedef struct { unsigned char fmt, pad; unsigned short w, h, pad2; unsigned off, bytes; } nat_page_t;
typedef struct { unsigned char n, idx[15]; } nat_group_t;
typedef struct
{
    unsigned name;
    unsigned short page, x, y, w, h;
    unsigned char fmt, half;
    unsigned short group;
    short clipl, clipt;
    unsigned short fw, fh;
} nat_frame_t;
static int nat_on = -1;                 /* -1 sin mirar, 0 apagado, 1 activo */
static int nat_test = 0;
static nat_page_t *nat_pages = NULL;
static nat_group_t *nat_groups = NULL;
static nat_frame_t *nat_frames = NULL;
static char *nat_names = NULL;
static int nat_npages = 0, nat_nframes = 0, nat_ngroups = 0;
static tex_entry *nat_te = NULL;        /* una por pagina */
static short *nat_hash = NULL;          /* nombre -> fotograma */
#define NAT_HMASK 4095
/* sprite del motor -> fotograma nativo */
#define NAT_SMAP 8192
typedef struct { const void *s; unsigned sig; short f; unsigned char stub; } nat_smap_t;
/* sprites sin pixeles (el PNG no se descodifica porque hay textura nativa): si alguna vez hace falta la
   ruta antigua, se descodifica entonces (contado) y se guarda aqui */
static s_sprite **nat_real = NULL;
extern s_sprite *compat_loadsprite_full(char *filename);
static nat_smap_t *nat_smap = NULL;
static unsigned nat_load_us = 0, nat_upload_us = 0, nat_vram = 0, nat_attached = 0, nat_mismatch = 0, nat_unknown = 0;

/* bancos: 64 huecos de 16 entradas; los primeros los usan los fondos (dclayers) */
static unsigned short pal_shadow[1024];
static unsigned char slot_kind[64];     /* 0 libre/desconocido, 1 PAL4, 2 cabeza PAL8, 3 resto PAL8 */
static unsigned slot_frame[64];         /* ultimo cuadro que lo uso */
static unsigned char slot_dirty[64];
static int slot_base = 16;
static const unsigned short white16[16] = { 0, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF,
                                            0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF };

static unsigned nat_strhash(const char *s)
{
    unsigned h = 2166136261u;
    for(; *s; s++)
    {
        char c = *s;
        if(c >= 'A' && c <= 'Z') c += 32;
        if(c == '\\') c = '/';
        h = (h ^ (unsigned char)c) * 16777619u;
    }
    return h;
}
static int nat_streq(const char *a, const char *b)
{
    for(; *a && *b; a++, b++)
    {
        char x = *a, y = *b;
        if(x >= 'A' && x <= 'Z') x += 32;
        if(x == '\\') x = '/';
        if(x != y) return 0;
    }
    return *a == *b;
}

static char nat_cur[96] = "data/dcspr_st1.bin";    /* paquete de sprites nativos residente (data/dcspr.bin = copia del de st1) */
static void nat_load(const char *packname);

static void nat_init(void)
{
    char m[8] = {0};
    int h;
    if(nat_on >= 0) return;
    nat_on = 0;
    h = openpackfile("data/dcnative.txt", packfile);
    if(h < 0) return;
    readpackfile(h, m, 7);
    closepackfile(h);
    printf("[nativo] data/dcnative.txt = %c\n", m[0]);
    if(m[0] < '1' || m[0] > '3') return;
    nat_test = m[0] - '1';      /* pruebas: 1 = PAL8 por la ruta antigua, 2 = mitad por la ruta antigua */
    nat_load("data/dcspr.bin");
}

static void nat_load(const char *packname)
{
    unsigned char hdr[24];
    int h, i, n;
    uint64 t0;
    unsigned char *buf;
    nat_on = 0;
    t0 = timer_us_gettime64();
    h = openpackfile(packname, packfile);
    if(h < 0) return;
    if(readpackfile(h, hdr, 24) != 24 || memcmp(hdr, "DCSP", 4)) { closepackfile(h); return; }
    nat_npages = hdr[8] | hdr[9] << 8;
    nat_nframes = hdr[12] | hdr[13] << 8;
    nat_ngroups = hdr[16] | hdr[17] << 8;
    n = hdr[20] | hdr[21] << 8 | hdr[22] << 16;
    nat_pages = malloc(nat_npages * sizeof(nat_page_t));
    nat_groups = malloc(nat_ngroups * sizeof(nat_group_t) + 1);
    nat_frames = malloc(nat_nframes * sizeof(nat_frame_t));
    nat_names = malloc(n);
    nat_te = calloc(nat_npages, sizeof(tex_entry));
    nat_hash = malloc((NAT_HMASK + 1) * sizeof(short));
    nat_smap = calloc(NAT_SMAP, sizeof(nat_smap_t));
    nat_real = calloc(nat_nframes, sizeof(s_sprite *));
    buf = memalign(32, 65536);
    if(!nat_pages || !nat_groups || !nat_frames || !nat_names || !nat_te || !nat_hash || !nat_smap || !buf)
    {
        printf("[nativo] sin memoria\n");
        closepackfile(h);
        free(buf);
        return;
    }
    readpackfile(h, nat_pages, nat_npages * 16);
    readpackfile(h, nat_groups, nat_ngroups * 16);
    readpackfile(h, nat_frames, nat_nframes * 28);
    readpackfile(h, nat_names, n);
    memset(nat_hash, 0xFF, (NAT_HMASK + 1) * sizeof(short));
    for(i = 0; i < nat_nframes; i++)
    {
        unsigned k = nat_strhash(nat_names + nat_frames[i].name) & NAT_HMASK;
        while(nat_hash[k] >= 0) k = (k + 1) & NAT_HMASK;
        nat_hash[k] = i;
    }
    nat_load_us = (unsigned)(timer_us_gettime64() - t0);
    /* paginas: lectura por trozos de 64 KB y subida directa (sin tocar los pixeles) */
    for(i = 0; i < nat_npages; i++)
    {
        nat_page_t *p = &nat_pages[i];
        unsigned a = pvr_mem_available(), done = 0;
        pvr_ptr_t tex;
        if(p->w > 1024 || p->h > 1024)
        {
            printf("[nativo] pagina %d de %dx%d: el PVR no la admite, sus sprites van por la ruta antigua\n", i, p->w, p->h);
            continue;
        }
        tex = pvr_mem_malloc(p->bytes);
        nat_vram += a - pvr_mem_available();
        if(!tex) { printf("[nativo] sin VRAM para la pagina %d\n", i); continue; }
        seekpackfile(h, p->off, SEEK_SET);
        while(done < p->bytes)
        {
            unsigned c = p->bytes - done > 65536 ? 65536 : p->bytes - done;
            uint64 t1;
            if(readpackfile(h, buf, c) != (int)c) break;
            t1 = timer_us_gettime64();
            pvr_txr_load(buf, (unsigned char *)tex + done, c);
            nat_upload_us += (unsigned)(timer_us_gettime64() - t1);
            done += c;
        }
        nat_te[i].tex = tex; nat_te[i].tw = p->w; nat_te[i].th = p->h;
        nat_te[i].used = done == p->bytes; nat_te[i].fmt = p->fmt; nat_te[i].key = &nat_te[i];
    }
    closepackfile(h);
    free(buf);
    nat_load_us = (unsigned)(timer_us_gettime64() - t0);
    nat_on = 1;
    printf("[nativo] %d paginas, %d fotogramas, %d grupos: VRAM %u KB, cargar+subir %u ms (subida %u ms), RAM tablas %d KB\n",
           nat_npages, nat_nframes, nat_ngroups, nat_vram / 1024, nat_load_us / 1000, nat_upload_us / 1000,
           (int)(nat_npages * 16 + nat_ngroups * 16 + nat_nframes * 28 + n + (NAT_HMASK + 1) * 2 +
                 NAT_SMAP * sizeof(nat_smap_t) + nat_npages * sizeof(tex_entry)) / 1024);
}

/* Paquete de sprites por nivel: al cargar un nivel, si el pak trae data/dcspr_<nivel>.bin se sustituye el paquete
   residente (se libera la VRAM del anterior y se sube el nuevo). Los sprites que siguen vivos (jugadores, etc.)
   se vuelven a enlazar por nombre al fotograma equivalente del paquete nuevo; los que no estan en el nuevo
   pierden la textura nativa y caen en la ruta antigua (se descodifican entonces, mas lento pero correcto). */
int dc_nat_find(const char *filename);
void dc_nat_switch(const char *levelfile)
{
    char name[96], base[48];
    const char *p, *q;
    int i, n = 0, kept = 0, lost = 0;
    nat_page_t *o_pages;
    nat_group_t *o_groups;
    nat_frame_t *o_frames;
    char *o_names;
    tex_entry *o_te;
    short *o_hash;
    nat_smap_t *o_smap;
    s_sprite **o_real;
    int o_npages, o_nframes;
    uint64 t0;

    if(!levelfile) return;
    nat_init();
    if(nat_on != 1) return;
    p = strrchr(levelfile, '/');
    q = strrchr(levelfile, '\\');
    if(q > p) p = q;
    p = p ? p + 1 : levelfile;
    for(; *p && *p != '.' && n < 47; p++, n++) base[n] = (*p >= 'A' && *p <= 'Z') ? *p + 32 : *p;
    base[n] = 0;
    snprintf(name, sizeof(name), "data/dcspr_%s.bin", base);
    if(!strcmp(name, nat_cur)) return;
    if(testpackfile(name, packfile) < 0) return;      /* sin paquete propio: se queda el actual */
    t0 = timer_us_gettime64();
    printf("[nativo] cambio de paquete: %s -> %s\n", nat_cur, name);
    pvr_wait_render_done();
    o_pages = nat_pages; o_groups = nat_groups; o_frames = nat_frames; o_names = nat_names; o_te = nat_te;
    o_hash = nat_hash; o_smap = nat_smap; o_real = nat_real; o_npages = nat_npages; o_nframes = nat_nframes;
    for(i = 0; i < o_npages; i++)
        if(o_te[i].tex) pvr_mem_free(o_te[i].tex);
    nat_pages = NULL; nat_groups = NULL; nat_frames = NULL; nat_names = NULL; nat_te = NULL;
    nat_hash = NULL; nat_smap = NULL; nat_real = NULL; nat_vram = 0;
    nat_load(name);
    if(nat_on == 1)
    {
        strncpy(nat_cur, name, sizeof(nat_cur) - 1);
        nat_cur[sizeof(nat_cur) - 1] = 0;
        for(i = 0; i < NAT_SMAP; i++)
        {
            nat_smap_t *e = &o_smap[i];
            int f;
            if(!e->s) continue;
            f = dc_nat_find(o_names + o_frames[e->f].name);
            if(f >= 0 && nat_frames[f].clipl == o_frames[e->f].clipl && nat_frames[f].clipt == o_frames[e->f].clipt &&
               nat_frames[f].fw == o_frames[e->f].fw && nat_frames[f].fh == o_frames[e->f].fh)
            {
                unsigned k;
                for(k = ((unsigned)(size_t)e->s * 2654435761u >> 11) & (NAT_SMAP - 1); nat_smap[k].s; k = (k + 1) & (NAT_SMAP - 1));
                nat_smap[k] = *e;
                nat_smap[k].f = f;
                kept++;
            }
            else lost++;
        }
    }
    else
    {
        printf("[nativo] el paquete nuevo no se pudo cargar: ruta antigua\n");
    }
    free(o_pages); free(o_groups); free(o_frames); free(o_names); free(o_te); free(o_hash); free(o_smap);
    if(o_real)
    {
        for(i = 0; i < o_nframes; i++) if(o_real[i]) { /* copias descodificadas: las sigue usando el sprite que las pidio */ }
        free(o_real);
    }
    printf("[nativo] enlaces conservados %d, perdidos %d, cambio en %u ms\n", kept, lost, (unsigned)((timer_us_gettime64() - t0) / 1000));
}

/* fotograma nativo por nombre de imagen (-1 si no hay) y su geometria */
int dc_nat_find(const char *filename)
{
    unsigned k;
    nat_init();
    if(nat_on != 1 || !filename) return -1;
    for(k = nat_strhash(filename) & NAT_HMASK; nat_hash[k] >= 0; k = (k + 1) & NAT_HMASK)
        if(nat_streq(filename, nat_names + nat_frames[nat_hash[k]].name)) return nat_hash[k];
    {
        /* el mod cita muchos fotogramas SIN extension ("frame data/chars/fire/fp1"); el paquete los guarda con ".png" */
        const char *sl = strrchr(filename, '/'), *bs = strrchr(filename, '\\');
        const char *base = sl > bs ? sl : bs;
        size_t n = strlen(filename);
        if(n < 120 && !strchr(base ? base : filename, '.'))
        {
            char tmp[128];
            memcpy(tmp, filename, n);
            memcpy(tmp + n, ".png", 5);
            for(k = nat_strhash(tmp) & NAT_HMASK; nat_hash[k] >= 0; k = (k + 1) & NAT_HMASK)
                if(nat_streq(tmp, nat_names + nat_frames[nat_hash[k]].name)) return nat_hash[k];
        }
    }
    return -1;
}
void dc_nat_geom(int f, int *fw, int *fh, int *clipl, int *clipt)
{
    nat_frame_t *fr = &nat_frames[f];
    *fw = fr->fw; *fh = fr->fh; *clipl = fr->clipl; *clipt = fr->clipt;
}

static unsigned nat_stubs = 0;
void dc_nat_attach(const char *filename, s_sprite *s, int clipl, int clipt, int stub)
{
    unsigned k;
    int f;
    nat_init();
    if(nat_on != 1 || !s || s->width <= 0) return;
    f = dc_nat_find(filename);
    if(f < 0)
    {
        extern int dc_profile;
        nat_unknown++;
        if(dc_profile) printf("[sin nativo] %s %dx%d\n", filename, s->width, s->height);
        return;
    }
    if(stub) nat_stubs++;
    {
        nat_frame_t *fr = &nat_frames[f];
        if(fr->clipl != clipl || fr->clipt != clipt || fr->fw != s->width || fr->fh != s->height)
        {
            nat_mismatch++;
            return;
        }
    }
    for(k = ((unsigned)(size_t)s * 2654435761u >> 11) & (NAT_SMAP - 1); nat_smap[k].s && nat_smap[k].s != s; k = (k + 1) & (NAT_SMAP - 1));
    nat_smap[k].s = s;
    nat_smap[k].sig = sprite_sig(s);
    nat_smap[k].f = f;
    nat_smap[k].stub = stub ? 1 : 0;
    nat_attached++;
}

static int nat_last_stub = 0;
static nat_frame_t *nat_lookup(s_sprite *s)
{
    unsigned k;
    nat_last_stub = 0;
    if(nat_on != 1) return NULL;
    for(k = ((unsigned)(size_t)s * 2654435761u >> 11) & (NAT_SMAP - 1); nat_smap[k].s; k = (k + 1) & (NAT_SMAP - 1))
        if(nat_smap[k].s == s)
        {
            if(nat_smap[k].sig != sprite_sig(s)) return NULL;
            nat_last_stub = nat_smap[k].stub;
            return &nat_frames[nat_smap[k].f];
        }
    return NULL;
}

/* sprite con pixeles para la ruta antigua: el propio, o el descodificado tarde si era un sprite vacio */
static s_sprite *nat_pixels(s_sprite *s, nat_frame_t *nf, int stub)
{
    int f;
    if(!stub || !nf) return s;
    f = (int)(nf - nat_frames);
    if(!nat_real[f])
    {
        uint64 t0 = timer_us_gettime64();
        nat_real[f] = compat_loadsprite_full(nat_names + nf->name);
        fc.late++;
        fc.late_us += (unsigned)(timer_us_gettime64() - t0);
        if(nat_real[f]) nat_real[f]->palette = s->palette;
    }
    return nat_real[f] ? nat_real[f] : s;
}

/* banco para unos colores; devuelve el numero de banco del PVR (PAL4: 0..63, PAL8: 0..3) o -1 */
static int pal_request(const unsigned short *cols, int fmt)
{
    int n = fmt == 1 ? 1 : 16, i, sl, best = -1;
    /* 1) ya esta en la paleta con el mismo contenido */
    for(sl = slot_base; sl + n <= 64; sl += (fmt == 1 ? 1 : 16))
    {
        if(fmt == 2 && (sl & 15)) continue;
        if(slot_kind[sl] != (fmt == 1 ? 1 : 2)) continue;
        if(!memcmp(&pal_shadow[sl * 16], cols, n * 32))
        {
            for(i = 0; i < n; i++) slot_frame[sl + i] = frame_no;
            return fmt == 1 ? sl : sl >> 4;
        }
    }
    /* 2) hueco que no haya usado NINGUNO de los ultimos cuadros: el PVR dibuja el cuadro anterior mientras se
          prepara este, asi que reescribir un banco que ese cuadro usa le cambia los colores (los sprites
          parpadeaban o desaparecian). Escribiendo solo bancos libres desde hace 3 cuadros no hace falta esperar. */
    for(sl = slot_base; sl + n <= 64; sl += (fmt == 1 ? 1 : 16))
    {
        int ok = 1;
        if(fmt == 2 && (sl & 15)) continue;
        for(i = 0; i < n; i++) if(slot_frame[sl + i] + 3 > frame_no && slot_frame[sl + i]) { ok = 0; break; }
        if(!ok) continue;
        if(best < 0 || slot_frame[sl] < slot_frame[best]) best = sl;
    }
    if(best < 0) return -1;
    memcpy(&pal_shadow[best * 16], cols, n * 32);
    for(i = 0; i < n; i++)
    {
        slot_kind[best + i] = fmt == 1 ? 1 : (i ? 3 : 2);
        slot_frame[best + i] = frame_no;
        slot_dirty[best + i] = 1;
    }
    return fmt == 1 ? best : best >> 4;
}

/* banco para un fotograma con la paleta de dibujo; cache del cuadro por (paleta, grupo, silueta) */
#define NAT_FCACHE 64
static struct { const void *pal; int group; unsigned frame; short bank; char ovl; } nat_fcache[NAT_FCACHE];
static int nat_nfc = 0;
static unsigned nat_fc_frame = 0;
/* ovl: banco para la mezcla overlay (2*src*dst): el indice transparente vale gris 0.5 para no tocar el fondo */
#define OVL_GREY 0x4210
static int nat_bank_for(nat_frame_t *nf, const unsigned *pal, int fill, int ovl)
{
    unsigned short cols[256];
    int i, g, bank;
    if(fill) ovl = 0;
    if(fill && nf->fmt == 2) { fc.fb_fill8++; return -1; }
    if((nat_test == 1 && nf->fmt == 2) || (nat_test == 2 && nf->half)) { fc.fb_over++; return -1; }
    g = nf->fmt == 1 ? (fill ? -2 : nf->group) : -1;
    if(nat_fc_frame != frame_no) { nat_fc_frame = frame_no; nat_nfc = 0; }
    for(i = 0; i < nat_nfc; i++)
        if(nat_fcache[i].pal == (fill ? NULL : (const void *)pal) && nat_fcache[i].group == g && nat_fcache[i].ovl == ovl)
        {
            if(nat_fcache[i].bank < 0) fc.fb_over++;
            return nat_fcache[i].bank;
        }
    if(nf->fmt == 1)
    {
        if(fill) memcpy(cols, white16, 32);
        else
        {
            nat_group_t *gr = &nat_groups[nf->group];
            cols[0] = 0;
            for(i = 0; i < 15; i++)
                cols[i + 1] = i < gr->n ? (pal ? c32_to_1555(pal[gr->idx[i]]) : (unsigned short)(0x8000 | (gr->idx[i] >> 3) * 0x421)) : 0;
        }
    }
    else
    {
        cols[0] = 0;
        for(i = 1; i < 256; i++) cols[i] = pal ? c32_to_1555(pal[i]) : (unsigned short)(0x8000 | (i >> 3) * 0x421);
    }
    if(ovl) cols[0] = OVL_GREY;
    bank = pal_request(cols, nf->fmt);
    if(bank < 0) fc.fb_over++;
    if(nat_nfc < NAT_FCACHE)
    {
        nat_fcache[nat_nfc].pal = fill ? NULL : (const void *)pal;
        nat_fcache[nat_nfc].group = g;
        nat_fcache[nat_nfc].bank = bank;
        nat_fcache[nat_nfc].ovl = (char)ovl;
        nat_nfc++;
    }
    return bank;
}

static void nat_begin_frame(void)
{
    int b = dc_layers_banks_used(), i;
    if(b * 16 != slot_base)
    {
        slot_base = b * 16;                   /* los fondos han cambiado: lo de debajo ya no es nuestro */
        for(i = 0; i < 64; i++) slot_kind[i] = 0;
    }
}

/* video.c: antes de pvr_scene_begin. Escribe los bancos nuevos cuando el render anterior ha terminado. */
void dc_spr_apply_palettes(void)
{
    int sl, i, any = 0, used = 0;
    for(sl = slot_base; sl < 64; sl++)
    {
        if(slot_frame[sl] == frame_no) used++;
        if(slot_dirty[sl]) any = 1;
    }
    if(used * 16 > (int)fc.entries) fc.entries = used * 16;
    if(!any) return;
    /* (sin pvr_wait_render_done: los bancos que se escriben no los usa ningun cuadro en vuelo) */
    for(sl = slot_base; sl < 64; sl++)
        if(slot_dirty[sl])
        {
            for(i = 0; i < 16; i++) pvr_set_pal_entry(sl * 16 + i, pal_shadow[sl * 16 + i]);
            slot_dirty[sl] = 0;
            fc.writes++;
        }
}

/* ------------------------------------------------------------------ registro de cuadros (en memoria) */
typedef struct
{
    unsigned frame;
    unsigned short ms10, logic10, draw10, nat, conv, conv10, scr, over, entries, writes, loads, load_ms;
    unsigned short vid10, vwait10, pwait10, rest10;     /* video_copy_screen, pvr_wait_ready, espera paletas, sin atribuir */
    unsigned short snd10;                               /* hilo de sonido (mezcla + streams) durante el cuadro */
    unsigned short polys, area_k, layers, larea_k;      /* quads/area (miles de px) de sprites y de capas */
    unsigned short scr10, scrn, spw10, spwn, sfx10, sfxn;   /* scripts, spawn(), arrancar efectos: ms*10 y veces */
    unsigned short ph10[12], ticks;                      /* ms*10 por fase de la logica y ticks del cuadro */
    unsigned short mus10, scrmax10, fn10;               /* musica; el script mas lento; la funcion mas lenta */
    char scrname[40], fnname[24];
    int camx;
} slow_t;
#define SLOW_MAX 200
static slow_t slow[SLOW_MAX];
static int nslow = 0, slow_lost = 0;
static unsigned long long st_sum_us = 0, st_logic_us = 0, st_draw_us = 0; static unsigned st_nsum = 0;
static unsigned st_frames, st_over, st_max_us, st_max_frame, st_nat, st_conv, st_conv_us, st_conv_kb, st_conv_max_us,
                st_scr, st_fb_nomap, st_fb_fill8, st_fb_over, st_writes, st_wait_max, st_entries_max, st_late, st_late_us, st_soft;
extern int compat_loads_n;
extern unsigned compat_loads_ms;
extern unsigned dc_vid_us, dc_vwait_us;
extern volatile unsigned dc_snd_us;
extern unsigned dc_layer_area, dc_layer_quads;
extern unsigned dc_script_us, dc_script_n, dc_spawn_us, dc_spawn_n, dc_sfx_us, dc_sfx_n;
extern unsigned dc_music_us, dc_script_max_us;
extern unsigned dc_ph_us[12], dc_ticks;
extern const char *dc_script_max_name;
unsigned dc_fn_max_us = 0;
char dc_fn_max_name[32];
static int last_loads_n = 0;
static unsigned last_loads_ms = 0;

struct dc_sacc { char name[40]; unsigned long long us; unsigned n; } dc_sacc[48];
int dc_sacc_n = 0;
struct dc_facc { void *f; char name[28]; unsigned long long us; unsigned n; } dc_facc[64];
int dc_facc_n = 0;

void dc_frame_dump(const char *why)
{
    int i;
    if(!st_frames) return;
    {
        extern void dc_ent_census(void);
        dc_ent_census();
    }
    {
        /* los 10 scripts que mas tiempo han gastado desde el ultimo volcado */
        int a, k, best;
        char used[48];
        memset(used, 0, sizeof(used));
        printf("   scripts por tiempo total (%u cuadros): ", st_frames);
        for(k = 0; k < 10; k++)
        {
            const char *nm, *sl;
            best = -1;
            for(a = 0; a < dc_sacc_n; a++)
                if(!used[a] && (best < 0 || dc_sacc[a].us > dc_sacc[best].us)) best = a;
            if(best < 0) break;
            used[best] = 1;
            nm = dc_sacc[best].name;
            sl = strrchr(nm, '/');
            printf("%s %llu ms/%u; ", sl ? sl + 1 : nm, dc_sacc[best].us / 1000, dc_sacc[best].n);
        }
        printf("\n");
        dc_sacc_n = 0;
        memset(used, 0, sizeof(used));
        printf("   funciones del motor por tiempo total: ");
        for(k = 0; k < 10; k++)
        {
            best = -1;
            for(a = 0; a < dc_facc_n && a < 48; a++)
                if(!used[a] && (best < 0 || dc_facc[a].us > dc_facc[best].us)) best = a;
            if(best < 0) break;
            used[best] = 1;
            printf("%s %llu ms/%u; ", dc_facc[best].name, dc_facc[best].us / 1000, dc_facc[best].n);
        }
        printf("\n");
        for(a = 0; a < dc_facc_n; a++) { dc_facc[a].us = 0; dc_facc[a].n = 0; }
    }
    if(st_nsum) printf("== MEDIA %s: %u.%u ms por cuadro = %u.%u fps (%u cuadros)\n", why, (unsigned)(st_sum_us / st_nsum / 1000), (unsigned)(st_sum_us / st_nsum / 100 % 10), (unsigned)(1000000ULL * st_nsum / st_sum_us), (unsigned)(10000000ULL * st_nsum / st_sum_us % 10), st_nsum);
    if(st_nsum) printf("   CPU medio por cuadro: logica %u.%u ms + dibujo %u.%u ms = %u.%u ms\n", (unsigned)(st_logic_us / st_nsum / 1000), (unsigned)(st_logic_us / st_nsum / 100 % 10), (unsigned)(st_draw_us / st_nsum / 1000), (unsigned)(st_draw_us / st_nsum / 100 % 10), (unsigned)((st_logic_us + st_draw_us) / st_nsum / 1000), (unsigned)((st_logic_us + st_draw_us) / st_nsum / 100 % 10));
    {
        extern unsigned dc_vconv_us, dc_vlist_us, dc_vdirty_n;
        printf("   video: conversion de la pantalla de software %u ms en %u cuadros (de %u); envio de listas al PVR %u ms en total\n",
               dc_vconv_us / 1000, dc_vdirty_n, st_frames, dc_vlist_us / 1000);
        {
            extern unsigned dc_vpart_us[5];
            printf("   video, partes (ms): paletas %u, abrir escena %u, lista opaca %u, lista translucida %u, cerrar escena %u\n",
                   dc_vpart_us[0] / 1000, dc_vpart_us[1] / 1000, dc_vpart_us[2] / 1000, dc_vpart_us[3] / 1000, dc_vpart_us[4] / 1000);
            memset(dc_vpart_us, 0, sizeof(dc_vpart_us));
        }
        dc_vconv_us = dc_vlist_us = dc_vdirty_n = 0;
    }
    st_sum_us = 0; st_logic_us = 0; st_draw_us = 0; st_nsum = 0;
    printf("== cuadros (%s): %u, por encima de 16.7 ms %u, maximo %u.%u ms (cuadro %u); ruta %s\n", why, st_frames, st_over,
           st_max_us / 1000, (st_max_us / 100) % 10, st_max_frame, nat_on == 1 ? "NATIVA" : "antigua");
    printf("   sprites nativos dibujados %u; a la ruta antigua: sin fotograma nativo %u, silueta PAL8 %u, sin banco libre %u\n",
           st_nat, st_fb_nomap, st_fb_fill8, st_fb_over);
    printf("   enlaces al cargar: %u sprites con fotograma nativo (%u sin descodificar el PNG), %u sin el (no estan en dcspr.bin), %u con recorte distinto\n",
           nat_attached, nat_stubs, nat_unknown, nat_mismatch);
    printf("   sprites sin pixeles descodificados tarde para la ruta antigua: %u (%u ms); dibujados por software (agua/mascara): %u\n",
           st_late, st_late_us / 1000, st_soft);
    printf("   conversiones antiguas (primer dibujado): %u, %u ms, %u KB, la peor en un cuadro %u.%u ms; pantallas convertidas %u\n",
           st_conv, st_conv_us / 1000, st_conv_kb, st_conv_max_us / 1000, (st_conv_max_us / 100) % 10, st_scr);
    printf("   paletas: maximo de entradas a la vez %u (de %d libres para sprites), bancos escritos %u, espera al render la peor %u us\n",
           st_entries_max, 1024 - slot_base * 16, st_writes, st_wait_max);
    {
        extern int mr_misses, mr_prefetched;
        printf("   musica: bloques leidos por delante %d, lecturas en el hilo del juego %d\n", mr_prefetched, mr_misses);
    }
    if(nslow)
        printf("   cuadro    ms logica dibujo video espPVR espPal resto | nativos conv ms  pant desb | entradas escritos | cargas ms | camara | sonido | quads area capas\n");
    /* anillo: se guardan los ULTIMOS SLOW_MAX cuadros lentos (el final del nivel, p. ej. el jefe) */
    for(i = 0; i < nslow; i++)
    {
        slow_t *s = &slow[slow_lost ? (slow_lost + i) % SLOW_MAX : i];
        printf("   %6u %4u.%u %4u.%u %4u.%u %3u.%u %4u.%u %4u.%u %4u.%u | %7u %4u %3u.%u %4u %4u | %8u %8u | %6u %5u | %d | %u.%u | spr %u %uk capas %u %uk | scripts %u.%u/%u spawn %u.%u/%u sfx %u.%u/%u musica %u.%u | peor script %u.%u %s | funcion %u.%u %s | ticks %u fases %u.%u %u.%u %u.%u %u.%u %u.%u %u.%u %u.%u %u.%u grav %u.%u mov %u.%u\n", s->frame,
               s->ms10 / 10, s->ms10 % 10, s->logic10 / 10, s->logic10 % 10, s->draw10 / 10, s->draw10 % 10,
               s->vid10 / 10, s->vid10 % 10, s->vwait10 / 10, s->vwait10 % 10, s->pwait10 / 10, s->pwait10 % 10,
               s->rest10 / 10, s->rest10 % 10,
               s->nat, s->conv, s->conv10 / 10, s->conv10 % 10, s->scr, s->over, s->entries, s->writes, s->loads, s->load_ms, s->camx,
               s->snd10 / 10, s->snd10 % 10, s->polys, s->area_k, s->layers, s->larea_k,
               s->scr10 / 10, s->scr10 % 10, s->scrn, s->spw10 / 10, s->spw10 % 10, s->spwn, s->sfx10 / 10, s->sfx10 % 10, s->sfxn,
               s->mus10 / 10, s->mus10 % 10, s->scrmax10 / 10, s->scrmax10 % 10, s->scrname, s->fn10 / 10, s->fn10 % 10, s->fnname,
               s->ticks, s->ph10[0] / 10, s->ph10[0] % 10, s->ph10[1] / 10, s->ph10[1] % 10, s->ph10[2] / 10, s->ph10[2] % 10,
               s->ph10[3] / 10, s->ph10[3] % 10, s->ph10[4] / 10, s->ph10[4] % 10, s->ph10[5] / 10, s->ph10[5] % 10,
               s->ph10[6] / 10, s->ph10[6] % 10, s->ph10[7] / 10, s->ph10[7] % 10,
               s->ph10[8] / 10, s->ph10[8] % 10, s->ph10[9] / 10, s->ph10[9] % 10);
    }
    if(slow_lost) printf("   (%d cuadros lentos anteriores no mostrados)\n", slow_lost);
    nslow = slow_lost = 0;
    { extern void dc_samp_dump(void); dc_samp_dump(); }
    st_frames = st_over = st_max_us = st_max_frame = st_nat = st_conv = st_conv_us = st_conv_kb = st_conv_max_us = 0;
    st_scr = st_fb_nomap = st_fb_fill8 = st_fb_over = st_writes = st_wait_max = st_entries_max = 0;
    st_late = st_late_us = st_soft = 0;
}

/* video.c (dc_prof_mark 0): fin de un cuadro */
void dc_frame_end(unsigned frame_us, unsigned logic_us, unsigned draw_us)
{
    extern float advancex;
    extern int pause;
    static int was_paused = 0;
    int loads = compat_loads_n - last_loads_n;
    unsigned load_ms = compat_loads_ms - last_loads_ms;
    last_loads_n = compat_loads_n;
    last_loads_ms = compat_loads_ms;
    st_frames++;
    if(frame_us < 500000) { st_sum_us += frame_us; st_logic_us += logic_us; st_draw_us += draw_us; st_nsum++; }
    if(frame_us > 17500) st_over++;
    if(frame_us > st_max_us) { st_max_us = frame_us; st_max_frame = frame_no; }
    st_nat += fc.nat; st_conv += fc.conv; st_conv_us += fc.conv_us; st_conv_kb += fc.conv_kb;
    if(fc.conv_us > st_conv_max_us) st_conv_max_us = fc.conv_us;
    st_scr += fc.scr_conv; st_fb_nomap += fc.fb_nomap; st_fb_fill8 += fc.fb_fill8; st_fb_over += fc.fb_over;
    st_writes += fc.writes;
    st_late += fc.late; st_late_us += fc.late_us; st_soft += fc.soft;
    if(fc.wait_us > st_wait_max) st_wait_max = fc.wait_us;
    if(fc.entries > st_entries_max) st_entries_max = fc.entries;
    if(frame_us > 20000)
    {
        {
            slow_t *s;
            if(nslow < SLOW_MAX) s = &slow[nslow++];
            else s = &slow[(slow_lost++) % SLOW_MAX];
            s->frame = frame_no;
            s->ms10 = frame_us > 6553500 ? 65535 : frame_us / 100;
            s->logic10 = logic_us > 6553500 ? 65535 : logic_us / 100;
            s->draw10 = draw_us > 6553500 ? 65535 : draw_us / 100;
            s->nat = fc.nat; s->conv = fc.conv; s->conv10 = fc.conv_us / 100; s->scr = fc.scr_conv;
            s->over = fc.fb_over; s->entries = fc.entries; s->writes = fc.writes;
            s->loads = loads; s->load_ms = load_ms;
            s->vid10 = dc_vid_us > 6553500 ? 65535 : dc_vid_us / 100;
            s->vwait10 = dc_vwait_us > 6553500 ? 65535 : dc_vwait_us / 100;
            s->pwait10 = fc.wait_us / 100;
            {
                unsigned acc = logic_us + draw_us + dc_vid_us;
                unsigned rest = frame_us > acc ? frame_us - acc : 0;
                s->rest10 = rest > 6553500 ? 65535 : rest / 100;
            }
            s->camx = (int)advancex;
            s->snd10 = dc_snd_us > 6553500 ? 65535 : dc_snd_us / 100;
            s->polys = fc.polys > 65535 ? 65535 : fc.polys;
            s->area_k = fc.area / 1000 > 65535 ? 65535 : fc.area / 1000;
            s->layers = dc_layer_quads > 65535 ? 65535 : dc_layer_quads;
            s->larea_k = dc_layer_area / 1000 > 65535 ? 65535 : dc_layer_area / 1000;
#define CLAMP16(v) ((v) > 65535 ? 65535 : (v))
            s->scr10 = CLAMP16(dc_script_us / 100); s->scrn = CLAMP16(dc_script_n);
            s->spw10 = CLAMP16(dc_spawn_us / 100); s->spwn = CLAMP16(dc_spawn_n);
            s->sfx10 = CLAMP16(dc_sfx_us / 100); s->sfxn = CLAMP16(dc_sfx_n);
            s->mus10 = CLAMP16(dc_music_us / 100); s->scrmax10 = CLAMP16(dc_script_max_us / 100);
            strncpy(s->scrname, dc_script_max_name ? dc_script_max_name : "-", sizeof(s->scrname) - 1);
            s->scrname[sizeof(s->scrname) - 1] = 0;
            { int pi; for(pi = 0; pi < 12; pi++) s->ph10[pi] = CLAMP16(dc_ph_us[pi] / 100); s->ticks = CLAMP16(dc_ticks); }
            s->fn10 = CLAMP16(dc_fn_max_us / 100);
            strncpy(s->fnname, dc_fn_max_us ? dc_fn_max_name : "-", sizeof(s->fnname) - 1);
            s->fnname[sizeof(s->fnname) - 1] = 0;
        }
    }
    dc_snd_us = 0;
    dc_layer_area = dc_layer_quads = 0;
    dc_script_us = dc_script_n = dc_spawn_us = dc_spawn_n = dc_sfx_us = dc_sfx_n = 0;
    dc_music_us = dc_script_max_us = dc_fn_max_us = 0;
    memset(dc_ph_us, 0, sizeof(dc_ph_us));
    dc_ticks = 0;
    dc_script_max_name = NULL;
    memset(&fc, 0, sizeof(fc));
    dc_vid_us = dc_vwait_us = 0;
    if(pause && !was_paused) dc_frame_dump("pausa");
    was_paused = pause;
}

/* textura de una pantalla (fondos de menu, etc.) */
static tex_entry *screen_texture(s_screen *sc, int transbg)
{
    int slot, w = sc->width, h = sc->height, tw, th, x, y, i;
    unsigned sig = (unsigned)w * 7u + (unsigned)h + (unsigned)transbg * 991u;
    tex_entry *e;
    unsigned short *buf, pal16[256];
    if(w <= 0 || h <= 0 || w > 1024 || h > 1024) return NULL;
    /* firma: muestras repartidas por la imagen */
    for(i = 0; i < 64; i++)
    {
        int px = (i * 37) % w, py = (i * 53) % h;
        if(sc->pixelformat == PIXEL_x8) sig = sig * 33u + ((unsigned char *)sc->data)[py * w + px];
        else sig = sig * 33u + ((unsigned *)sc->data)[py * w + px];
    }
    if(sc->pixelformat == PIXEL_x8 && sc->palette) sig ^= ((unsigned *)sc->palette)[1] * 3u + ((unsigned *)sc->palette)[200];
    e = find_entry(sc, NULL, sig, &slot);
    if(e) { e->last = frame_no; return e; }
    fc.scr_conv++;
    {
        extern int dc_profile;
        static int nprint = 0;
        if(dc_profile && nprint < 60) { nprint++; printf("[pantalla] cuadro %u convierte pantalla %dx%d fmt %d transbg %d slot libre %d\n", frame_no, w, h, sc->pixelformat, transbg, slot); }
    }
    if(slot < 0) { evict_one(); find_entry(sc, NULL, sig, &slot); if(slot < 0) return NULL; }
    tw = pow2(w); th = pow2(h);
    if(tw < 16) tw = 16;
    buf = conv_buffer(tw * h);
    if(!buf) return NULL;
    if(sc->pixelformat == PIXEL_x8)
    {
        for(i = 0; i < 256; i++) pal16[i] = sc->palette ? c32_to_1555(((unsigned *)sc->palette)[i]) : 0x8000 | (i >> 3) * 0x421;
        if(transbg) pal16[0] = 0;
        for(y = 0; y < h; y++)
        {
            const unsigned char *s = (const unsigned char *)sc->data + y * w;
            unsigned short *d = buf + y * tw;
            for(x = 0; x < w; x++) d[x] = pal16[s[x]];
        }
    }
    else if(sc->pixelformat == PIXEL_32)
    {
        for(y = 0; y < h; y++)
        {
            const unsigned *s = (const unsigned *)sc->data + y * w;
            unsigned short *d = buf + y * tw;
            for(x = 0; x < w; x++)
                d[x] = ((transbg && !s[x]) || s[x] == DC_SCREEN_KEY) ? 0 : c32_to_1555(s[x]);
        }
    }
    else
    {
        conv_done(buf);
        return NULL;
    }
    e = &cache[slot];
    e->tex = vram_alloc(tw * th * 2);
    if(!e->tex) { conv_done(buf); memset(e, 0, sizeof(*e)); return NULL; }
    pvr_txr_load(buf, e->tex, tw * h * 2);
    conv_done(buf);
    e->key = sc; e->pal = NULL; e->sig = sig;
    e->tw = tw; e->th = th; e->w = w; e->h = h;
    e->bytes = tw * th * 2; e->last = frame_no; e->used = 1;
    cache_bytes += e->bytes; cache_count++;
    return e;
}

/* ------------------------------------------------------------------ comandos del cuadro */

#define MAX_CMDS 900
enum { C_QUAD, C_LAYER };

typedef struct
{
    unsigned char type, mode, textured, point;
    short layer, bank;              /* bank: banco de paleta de un sprite nativo (-1 = el de la textura) */
    tex_entry *t;
    float x[4], y[4], u[4], v[4];
    unsigned col;                   /* color base (rgb) */
} cmd_t;

static cmd_t cmds[MAX_CMDS];
static int ncmds = 0, ready = 0;
static short layer_order[256];
static int nlayers_q = 0, next_layer = 0;
static int clip_w = 480, clip_h = 272;

void dc_spr_invalidate(void)
{
    ready = 0;
    ncmds = 0;
}

int dc_spr_frame_ready(void)
{
    return ready;
}

void dc_spr_begin_frame(void)
{
    int i, j;
    frame_no++;
    ncmds = 0;
    ready = 0;
    if(nat_on == 1) nat_begin_frame();
    clip_w = videomodes.hRes;
    clip_h = videomodes.vRes;
    /* capas de nivel ordenadas por z (estable) para intercalarlas */
    nlayers_q = dc_layers_qcount();
    if(nlayers_q > 256) nlayers_q = 256;
    for(i = 0; i < nlayers_q; i++) layer_order[i] = i;
    for(i = 1; i < nlayers_q; i++)
    {
        short k = layer_order[i];
        for(j = i - 1; j >= 0 && dc_layers_qz(layer_order[j]) > dc_layers_qz(k); j--) layer_order[j + 1] = layer_order[j];
        layer_order[j + 1] = k;
    }
    next_layer = 0;
}

static void flush_layers(int z, int all)
{
    while(next_layer < nlayers_q && (all || dc_layers_qz(layer_order[next_layer]) <= z) && ncmds < MAX_CMDS)
    {
        cmds[ncmds].type = C_LAYER;
        cmds[ncmds].layer = layer_order[next_layer];
        ncmds++;
        next_layer++;
    }
}

void dc_spr_end_frame(void)
{
    flush_layers(0, 1);
    ready = 1;
}

/* modo de mezcla del motor -> nuestro: 0 normal, 1 mitad, 2 pantalla, 3 multiplicar, 4 sumar */
static int blend_of(int alpha)
{
    switch(alpha)
    {
    case 1: return 2;
    case 2: return 3;
    case 5: return 4;
    case 3: return 5;   /* overlay: aprox. 2*src*dst (gris 128 = sin cambio, oscuros siguen oscuros) */
    case 4:
    case 6: return 1;
    default: return 0;
    }
}

/* recorta un quad alineado a los ejes contra el rectangulo de pantalla */
static int clip_axis(cmd_t *c, float cx0, float cy0, float cx1, float cy1)
{
    float x0 = c->x[0], x1 = c->x[1], y0 = c->y[0], y1 = c->y[2];
    float u0 = c->u[0], u1 = c->u[1], v0 = c->v[0], v1 = c->v[2];
    float nx0 = x0, nx1 = x1, ny0 = y0, ny1 = y1;
    if(x1 < x0) { float t = x0; x0 = x1; x1 = t; t = u0; u0 = u1; u1 = t; nx0 = x0; nx1 = x1; }
    if(y1 < y0) { float t = y0; y0 = y1; y1 = t; t = v0; v0 = v1; v1 = t; ny0 = y0; ny1 = y1; }
    if(x1 <= cx0 || x0 >= cx1 || y1 <= cy0 || y0 >= cy1) return 0;
    if(nx0 < cx0) nx0 = cx0;
    if(nx1 > cx1) nx1 = cx1;
    if(ny0 < cy0) ny0 = cy0;
    if(ny1 > cy1) ny1 = cy1;
    if(x1 > x0)
    {
        float du = (u1 - u0) / (x1 - x0);
        float a = u0 + (nx0 - x0) * du, b = u0 + (nx1 - x0) * du;
        u0 = a; u1 = b;
    }
    if(y1 > y0)
    {
        float dv = (v1 - v0) / (y1 - y0);
        float a = v0 + (ny0 - y0) * dv, b = v0 + (ny1 - y0) * dv;
        v0 = a; v1 = b;
    }
    c->x[0] = c->x[2] = nx0; c->x[1] = c->x[3] = nx1;
    c->y[0] = c->y[1] = ny0; c->y[2] = c->y[3] = ny1;
    c->u[0] = c->u[2] = u0; c->u[1] = c->u[3] = u1;
    c->v[0] = c->v[1] = v0; c->v[2] = c->v[3] = v1;
    return 1;
}

static void software_fallback_sprite(int x, int y, s_sprite *s, s_drawmethod *dm)
{
    extern s_screen *vscreen;
    /* el dibujo por software necesita pixeles: si es un sprite vacio (fotograma nativo sin PNG descodificado),
       se usan los de verdad (descodificados una vez). Antes no pintaba nada: Arthur quieto desaparecia. */
    nat_frame_t *nf = nat_on == 1 ? nat_lookup(s) : NULL;
    s_sprite *px = s;
    fc.soft++;
    if(nf && nat_last_stub)
    {
        px = nat_pixels(s, nf, 1);
        if(px != s)
        {
            px->centerx = s->centerx;           /* el pivote es el del sprite que pide el motor */
            px->centery = s->centery;
            px->palette = s->palette;
        }
    }
    putsprite(x, y, px, vscreen, dm);
    dc_overlay_dirty = 1;
}

static void emit_one_sprite(int x, int y, s_sprite *s, s_drawmethod *dm, int flag)
{
    cmd_t *c;
    tex_entry *t = NULL;
    const unsigned *pal;
    nat_frame_t *nf, *nf0;
    float zx = 1, zy = 1, cx, cy, l, tp, r, b, shift = 0, uw, vh;
    int fill, i, rot = 0, bank = -1, stub, mode;
    /* traza (solo con data/dcdebug.txt, dc_trz): descartes y sprites grandes, 1 vez cada 120 cuadros */
    int trz = dc_trz && s && (frame_no % 120) == 0;
    if(ncmds >= MAX_CMDS)
    {
        if(dc_trz && (frame_no % 120) == 0)
            printf("[dibujo] DESCARTADO: buffer de comandos lleno (%d de %d), sprite %dx%d\n", ncmds, MAX_CMDS, s ? s->width : 0, s ? s->height : 0);
        return;
    }
    if(flag && (!dm->scalex || !dm->scaley)) return;
    fill = flag && dm->fillcolor != TRANSPARENT_IDX;
    pal = (const unsigned *)((flag && dm->table) ? dm->table : s->palette);
    mode = flag ? blend_of(dm->alpha) : 0;
    nf = nat_on == 1 ? nat_lookup(s) : NULL;
    nf0 = nf;
    stub = nat_last_stub;
    /* pagina que el PVR no admite (mas de 1024 de lado: el texto de los creditos de end3) o que no cupo en VRAM:
       el sprite va por la ruta antigua / software con sus pixeles de verdad */
    if(nf && (!nat_te[nf->page].used || nat_te[nf->page].tw > 1024 || nat_te[nf->page].th > 1024)) nf = NULL;
    if(nf)
    {
        bank = nat_bank_for(nf, pal, fill, mode == 5);
        if(bank < 0) nf = NULL;
        else { t = &nat_te[nf->page]; fc.nat++; }
    }
    else if(nat_on == 1) fc.fb_nomap++;
    if(!nf)
    {
        prep_t *pp = nprep ? prep_find(s) : NULL;
        uint64 t0 = pp && !pp->first_frame ? timer_us_gettime64() : 0;
        t = pp ? prep_texture(pp, s, pal, fill) : NULL;
        if(!t) t = sprite_texture(nat_pixels(s, nf0, stub), pal, fill);
        if(t0 && t)
        {
            pp->first_us = (unsigned)(timer_us_gettime64() - t0);
            pp->first_frame = frame_no;
        }
    }
    if(dc_trz && flag && (dm->scalex > 256 || dm->scaley > 256) && s->width * s->height > 2000)
    {
        /* traza: cada sprite ampliado distinto, una vez (el caballo de los finales desaparecia a ratos) */
        static const void *seen[48];
        static int nseen = 0;
        int k;
        for(k = 0; k < nseen && seen[k] != (const void *)s; k++);
        if(k == nseen && nseen < 48)
        {
            seen[nseen++] = s;
            printf("[ampliado] %s %dx%d nativo %s%s fmt %d mitad %d pag %d banco %d tabla %s textura %s %dx%d\n",
                   nf0 ? nat_names + nf0->name : "?", s->width, s->height, nf0 ? (nf ? "si" : "RECHAZADO") : "no", stub ? " (vacio)" : "",
                   nf0 ? nf0->fmt : 0, nf0 ? nf0->half : 0, nf0 ? nf0->page : -1, bank, (flag && dm->table) ? "si" : "no",
                   (t && t->used) ? "ok" : "NO HAY", t ? t->tw : 0, t ? t->th : 0);
        }
    }
    if(!t || !t->used)
    {
        if(trz && s->width * s->height > 8000)
            printf("[dibujo] SIN TEXTURA: sprite %dx%d en %d,%d nativo %d (nf %s) VRAM libre %u KB\n", s->width, s->height, x, y,
                   nat_on == 1, nf0 ? "si" : "no", (unsigned)(pvr_mem_available() / 1024));
        return;
    }
    if(trz && s->width * s->height > 150000)
        printf("[dibujo] grande: %dx%d en %d,%d (pivote %d,%d) textura %s %dx%d modo %d\n", s->width, s->height, x, y,
               s->centerx, s->centery, nf0 ? "nativa" : "dinamica", t->tw, t->th, mode);
    cx = s->centerx + (flag ? dm->centerx : 0);
    cy = s->centery + (flag ? dm->centery : 0);
    if(flag)
    {
        zx = dm->scalex / 256.0f;
        zy = dm->scaley / 256.0f;
        shift = dm->shiftx / 256.0f;
        rot = dm->rotate;
    }
    l = -cx * zx;
    tp = -cy * zy;
    r = l + s->width * zx;
    b = tp + s->height * zy;
    {
        /* textura a la mitad: mismo quad (tamano, pivote), la mitad de texeles; recorte impar = medio texel */
        int half = nf ? nf->half : t->half;
        float hs = half ? 0.5f : 1.0f;
        float ou = half ? (float)(s->offsetx & 1) * 0.5f / t->tw : 0, ov = half ? (float)(s->offsety & 1) * 0.5f / t->th : 0;
        float u0 = (nf ? (float)nf->x / t->tw : t->u0) + ou, v0 = (nf ? (float)nf->y / t->th : t->v0) + ov;
        uw = u0 + (float)s->width * hs / t->tw;
        vh = v0 + (float)s->height * hs / t->th;
        c = &cmds[ncmds];
        c->type = C_QUAD;
        c->textured = 1;
        c->t = t;
        c->bank = nf ? bank : -1;
        c->point = nf ? half : (t->half && dc_prep_point);
        /* sprite ampliado por el juego (el caballo de los finales va a escala 2x): sin filtro en TODOS sus fotogramas.
           Si no, los guardados a la mitad salian nitidos y los enteros suavizados, y al alternarse la animacion
           "palpitaba". El motor original amplia sin filtro. */
        if(zx > 1.0f || zy > 1.0f) c->point = 1;
        c->x[0] = l; c->y[0] = tp; c->u[0] = u0; c->v[0] = v0;
        c->x[1] = r; c->y[1] = tp; c->u[1] = uw; c->v[1] = v0;
        c->x[2] = l; c->y[2] = b;  c->u[2] = u0; c->v[2] = vh;
        c->x[3] = r; c->y[3] = b;  c->u[3] = uw; c->v[3] = vh;
    }
    if(flag && dm->flipx) for(i = 0; i < 4; i++) c->x[i] = -c->x[i];
    if(flag && dm->flipy) { for(i = 0; i < 4; i++) c->y[i] = -c->y[i]; shift = -shift; }
    if(shift != 0) for(i = 0; i < 4; i++) c->x[i] += c->y[i] * shift;
    if(rot)
    {
        float a = rot * (float)M_PI / 180.0f, sa = sinf(a), ca = cosf(a);
        for(i = 0; i < 4; i++)
        {
            float px = c->x[i], py = c->y[i];
            c->x[i] = px * ca - py * sa;
            c->y[i] = px * sa + py * ca;
        }
    }
    for(i = 0; i < 4; i++) { c->x[i] += x; c->y[i] += y; }
    if(!rot && shift == 0)
    {
        float x0 = 0, y0 = 0, x1 = clip_w, y1 = clip_h;
        if(flag && dm->clipw > 0 && dm->cliph > 0)
        {
            if(dm->clipx > x0) x0 = dm->clipx;
            if(dm->clipy > y0) y0 = dm->clipy;
            if(dm->clipx + dm->clipw < x1) x1 = dm->clipx + dm->clipw;
            if(dm->clipy + dm->cliph < y1) y1 = dm->clipy + dm->cliph;
        }
        if(!clip_axis(c, x0, y0, x1, y1))
        {
            if(trz && s->width * s->height > 150000)
                printf("[dibujo] grande FUERA de pantalla: %dx%d en %d,%d (pantalla %.0fx%.0f)\n", s->width, s->height, x, y, x1, y1);
            return;
        }
    }
    /* overlay sin banco nativo (textura de la ruta antigua, transparente = 0): como antes, a la mitad */
    if(mode == 5 && (!nf || fill)) mode = 1;
    c->mode = mode;
    c->col = fill ? (dm->fillcolor & 0xFFFFFF) : 0xFFFFFF;
    ncmds++;
}

/* sprite mas alto de 1024 sin transformar (los creditos de end3): por tiras de textura. Devuelve 1 si lo ha dibujado;
   0 = que vaya por software como antes (transformado, sin VRAM...). */
static int emit_tall_sprite(int x, int y, s_sprite *s, s_drawmethod *dm, int flag)
{
    nat_frame_t *nf;
    s_sprite *px = s;
    const unsigned *pal;
    int b, nb, mode, first = ncmds;
    float x0 = 0, y0 = 0, x1 = clip_w, y1 = clip_h, zx = 1, zy = 1, left, top;
    if(s->width > 1024 || s->height <= 1024) return 0;
    if(flag && (dm->scalex <= 0 || dm->scaley <= 0 || dm->rotate || dm->shiftx || dm->flipx || dm->flipy ||
                dm->fillcolor != TRANSPARENT_IDX || dm->xrepeat > 1 || dm->yrepeat > 1 || dm->water.watermode))
    {
        static int told = 0;
        if(!told++) printf("[dibujo] sprite alto %dx%d por software: escala %d/%d giro %d shift %d flip %d/%d relleno %d rep %d/%d agua %d\n",
                           s->width, s->height, dm->scalex, dm->scaley, dm->rotate, dm->shiftx, dm->flipx, dm->flipy,
                           dm->fillcolor, dm->xrepeat, dm->yrepeat, dm->water.watermode);
        return 0;
    }
    if(s->mask) { static int told = 0; if(!told++) printf("[dibujo] sprite alto con mascara: por software\n"); return 0; }
    nf = nat_on == 1 ? nat_lookup(s) : NULL;
    if(nf && nat_last_stub) px = nat_pixels(s, nf, 1);      /* fotograma nativo sin pixeles: los de verdad */
    if(!px || px->width != s->width || px->height != s->height)
    {
        static int told = 0;
        if(!told++) printf("[dibujo] sprite alto %dx%d: pixeles %dx%d, por software\n", s->width, s->height, px ? px->width : 0, px ? px->height : 0);
        return 0;
    }
    pal = (const unsigned *)((flag && dm->table) ? dm->table : s->palette);
    mode = flag ? blend_of(dm->alpha) : 0;
    if(mode == 5) mode = 1;
    if(flag) { zx = dm->scalex / 256.0f; zy = dm->scaley / 256.0f; }
    left = x - (s->centerx + (flag ? dm->centerx : 0)) * zx;
    top = y - (s->centery + (flag ? dm->centery : 0)) * zy;
    if(flag && dm->clipw > 0 && dm->cliph > 0)
    {
        if(dm->clipx > x0) x0 = dm->clipx;
        if(dm->clipy > y0) y0 = dm->clipy;
        if(dm->clipx + dm->clipw < x1) x1 = dm->clipx + dm->clipw;
        if(dm->clipy + dm->cliph < y1) y1 = dm->clipy + dm->cliph;
    }
    nb = (s->height + BAND_H - 1) / BAND_H;
    for(b = 0; b < nb; b++)
    {
        int bh = s->height - b * BAND_H;
        float by0 = top + b * BAND_H * zy;
        tex_entry *t;
        cmd_t *c;
        if(bh > BAND_H) bh = BAND_H;
        if(by0 + bh * zy <= y0 || by0 >= y1) continue;     /* tira fuera de pantalla: ni se crea */
        if(ncmds >= MAX_CMDS) break;
        t = band_texture(px, pal, b);
        if(!t || !t->used)
        {
            static int told = 0;
            if(!told++) printf("[dibujo] sprite alto %dx%d: sin textura para la tira %d (VRAM libre %u KB), por software\n",
                               s->width, s->height, b, (unsigned)(pvr_mem_available() / 1024));
            ncmds = first;
            return 0;
        }
        c = &cmds[ncmds];
        /* sin filtro (como el escalado por software del motor, y sin costuras entre tiras) */
        c->type = C_QUAD; c->textured = 1; c->t = t; c->bank = -1; c->point = 1;
        c->x[0] = c->x[2] = left; c->x[1] = c->x[3] = left + s->width * zx;
        c->y[0] = c->y[1] = by0; c->y[2] = c->y[3] = by0 + bh * zy;
        c->u[0] = c->u[2] = 0; c->u[1] = c->u[3] = (float)s->width / t->tw;
        c->v[0] = c->v[1] = 0; c->v[2] = c->v[3] = (float)bh / t->th;
        if(!clip_axis(c, x0, y0, x1, y1)) continue;
        c->mode = mode;
        c->col = 0xFFFFFF;
        ncmds++;
    }
    return 1;
}

void dc_spr_emit_sprite(int x, int y, int z, int sortid, void *sprite, void *drawmethod)
{
    s_sprite *s = (s_sprite *)sprite;
    s_drawmethod *dm = (s_drawmethod *)drawmethod;
    int flag = dm && dm->flag;
    int xrep = 1, yrep = 1, xspan = 0, yspan = 0, i, j;
    (void)sortid;
    if(!s) return;
    flush_layers(z, 0);
    /* mas de 1024 de lado no cabe en ninguna textura del PVR (el rollo de creditos de end3, 416 x ~3000): por software */
    if((flag && (dm->water.watermode || s->mask)) || s->width > 1024 || s->height > 1024)
    {
        if(emit_tall_sprite(x, y, s, dm, flag)) return;
        {
            static int told_w = 0, told_h = 0;
            if(told_w != s->width || told_h != s->height)
            {
                told_w = s->width; told_h = s->height;
                printf("[dibujo] por software: sprite %dx%d flag %d agua %d mascara %d\n", s->width, s->height, flag,
                       flag ? dm->water.watermode : 0, s->mask ? 1 : 0);
            }
        }
        software_fallback_sprite(x, y, s, dm);
        return;
    }
    if(flag)
    {
        xrep = dm->xrepeat; yrep = dm->yrepeat; xspan = dm->xspan; yspan = dm->yspan;
    }
    for(j = 0; j < yrep; j++)
        for(i = 0; i < xrep; i++)
            emit_one_sprite(x + i * xspan, y + j * yspan, s, dm, flag);
}

void dc_spr_emit_screen(int x, int y, int z, int sortid, void *screen, void *drawmethod)
{
    s_screen *sc = (s_screen *)screen;
    s_drawmethod *dm = (s_drawmethod *)drawmethod;
    int flag = dm && dm->flag;
    tex_entry *t;
    cmd_t *c;
    extern int pause;
    (void)sortid;
    /* en pausa la pantalla es la imagen congelada del juego (con personajes y marcador):
       todas las capas del nivel van por debajo */
    flush_layers(z, pause ? 1 : 0);
    if(!sc || ncmds >= MAX_CMDS) return;
    if(flag && (dm->water.watermode == 1 || dm->water.watermode == 2) && dm->scalex == 256 && dm->scaley == 256 && !dm->rotate &&
       dm->water.wavelength > 0 && dm->water.amplitude > 0)
    {
        /* agua nativa: el motor copia el fondo linea a linea desplazada en x segun un seno (gfx_draw_water). En vez de la
           copia por software (y el volcado de toda la pantalla al PVR cada cuadro) se emiten tiras de 2 lineas de la textura,
           cada una con su desplazamiento. */
        tex_entry *tw = screen_texture(sc, dm->transbg);
        if(tw)
        {
            extern float _sinfactors[256];
            int amp = dm->water.amplitude, time = dm->water.wavetime, rx = dm->xrepeat > 0 ? dm->xrepeat : 0, ry = dm->yrepeat > 0 ? dm->yrepeat : 0;
            int s0 = time % 256, u, ii, jj, r, h = sc->height, w = sc->width;
            float wl = 256.0f / dm->water.wavelength;
            if(s0 < 0) s0 += 256;
            u = dm->water.watermode == 1 ? (int)(_sinfactors[s0] * amp + 0.5f) : amp;
            for(jj = 0; jj < ry; jj++)
                for(ii = 0; ii < rx; ii++)
                {
                    int dx = x + ii * dm->xspan, dy = y + jj * dm->yspan;
                    for(r = 0; r < h; r += 2)
                    {
                        int hh = h - r < 2 ? h - r : 2, idx, sh;
                        cmd_t *c;
                        if(ncmds >= MAX_CMDS - 8) return;
                        if(dy + r + hh <= 0 || dy + r >= clip_h) continue;
                        idx = (int)(s0 + r * wl) % 256;
                        sh = (int)(_sinfactors[idx] * amp + 0.5f) - u;
                        c = &cmds[ncmds];
                        c->type = C_QUAD; c->textured = 1; c->t = tw; c->bank = -1; c->point = 0;
                        c->x[0] = c->x[2] = (float)(dx + sh); c->x[1] = c->x[3] = (float)(dx + sh + w);
                        c->y[0] = c->y[1] = (float)(dy + r); c->y[2] = c->y[3] = (float)(dy + r + hh);
                        c->u[0] = c->u[2] = 0; c->u[1] = c->u[3] = (float)w / tw->tw;
                        c->v[0] = c->v[1] = (float)r / tw->th; c->v[2] = c->v[3] = (float)(r + hh) / tw->th;
                        if(!clip_axis(c, 0, 0, clip_w, clip_h)) continue;
                        c->mode = blend_of(dm->alpha);
                        if(c->mode == 5) c->mode = 1;
                        c->col = 0xFFFFFF;
                        ncmds++;
                    }
                }
            return;
        }
    }
    if(flag && (dm->water.watermode || dm->scalex != 256 || dm->scaley != 256 || dm->rotate ||
                dm->xrepeat > 1 || dm->yrepeat > 1))
    {
        extern s_screen *vscreen;
        putscreen(vscreen, sc, x, y, dm);
        dc_overlay_dirty = 1;
        return;
    }
    t = screen_texture(sc, flag && dm->transbg);
    if(!t)
    {
        extern s_screen *vscreen;
        putscreen(vscreen, sc, x, y, dm);
        dc_overlay_dirty = 1;
        return;
    }
    c = &cmds[ncmds];
    c->type = C_QUAD; c->textured = 1; c->t = t; c->bank = -1; c->point = 0;
    c->x[0] = c->x[2] = x; c->x[1] = c->x[3] = x + sc->width;
    c->y[0] = c->y[1] = y; c->y[2] = c->y[3] = y + sc->height;
    c->u[0] = c->u[2] = 0; c->u[1] = c->u[3] = (float)sc->width / t->tw;
    c->v[0] = c->v[1] = 0; c->v[2] = c->v[3] = (float)sc->height / t->th;
    if(!clip_axis(c, 0, 0, clip_w, clip_h)) return;
    c->mode = flag ? blend_of(dm->alpha) : 0;
    if(c->mode == 5) c->mode = 1;   /* overlay en pantallas: transparente = 0, se queda a la mitad */
    c->col = 0xFFFFFF;
    ncmds++;
}

void dc_spr_emit_box(int x, int y, int w, int h, int z, int colour, void *drawmethod)
{
    s_drawmethod *dm = (s_drawmethod *)drawmethod;
    int flag = dm && dm->flag;
    cmd_t *c;
    flush_layers(z, 0);
    if(ncmds >= MAX_CMDS || w <= 0 || h <= 0) return;
    c = &cmds[ncmds];
    c->type = C_QUAD; c->textured = 0; c->t = NULL;
    c->x[0] = c->x[2] = x; c->x[1] = c->x[3] = x + w;
    c->y[0] = c->y[1] = y; c->y[2] = c->y[3] = y + h;
    memset(c->u, 0, sizeof(c->u)); memset(c->v, 0, sizeof(c->v));
    if(!clip_axis(c, 0, 0, clip_w, clip_h)) return;
    c->mode = flag ? blend_of(dm->alpha) : 0;
    c->col = (unsigned)colour & 0xFFFFFF;
    ncmds++;
}

void dc_spr_emit_line(int x0, int y0, int x1, int y1, int z, int colour, void *drawmethod)
{
    /* linea como quad de 1 px de grosor */
    s_drawmethod *dm = (s_drawmethod *)drawmethod;
    int flag = dm && dm->flag;
    float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy), nx, ny;
    cmd_t *c;
    flush_layers(z, 0);
    if(ncmds >= MAX_CMDS) return;
    if(len < 0.5f) { dc_spr_emit_box(x0, y0, 1, 1, z, colour, drawmethod); return; }
    nx = -dy / len * 0.5f; ny = dx / len * 0.5f;
    c = &cmds[ncmds];
    c->type = C_QUAD; c->textured = 0; c->t = NULL;
    c->x[0] = x0 + nx; c->y[0] = y0 + ny;
    c->x[1] = x1 + nx; c->y[1] = y1 + ny;
    c->x[2] = x0 - nx; c->y[2] = y0 - ny;
    c->x[3] = x1 - nx; c->y[3] = y1 - ny;
    memset(c->u, 0, sizeof(c->u)); memset(c->v, 0, sizeof(c->v));
    c->mode = flag ? blend_of(dm->alpha) : 0;
    c->col = (unsigned)colour & 0xFFFFFF;
    ncmds++;
}

/* ------------------------------------------------------------------ dibujo */

static void set_blend(pvr_poly_cxt_t *cxt, int mode)
{
    cxt->depth.comparison = PVR_DEPTHCMP_GREATER;     /* contra la profundidad de lo opaco/recortado de este cuadro */
    cxt->depth.write = PVR_DEPTHWRITE_DISABLE;
    cxt->gen.culling = PVR_CULLING_NONE;
    switch(mode)
    {
    case 2:     /* pantalla */
        cxt->blend.src = PVR_BLEND_ONE;
        cxt->blend.dst = PVR_BLEND_INVDESTCOLOR;
        break;
    case 3:     /* multiplicar */
        cxt->blend.src = PVR_BLEND_DESTCOLOR;
        cxt->blend.dst = PVR_BLEND_INVSRCALPHA;
        break;
    case 4:     /* dodge del motor: dst / (1 - src). Antes se hacia ADITIVO (src + dst), que SUMA el color de la imagen
                   y subia todos los negros del juego (~14/255). Aproximacion: dst * (1 + src) = src*dst + dst:
                   un negro (dst = 0) sigue siendo negro. */
        cxt->blend.src = PVR_BLEND_DESTCOLOR;
        cxt->blend.dst = PVR_BLEND_ONE;
        break;
    case 5:     /* overlay aproximado: src*dst + dst*src (en el destino DESTCOLOR = color de la fuente) */
        cxt->blend.src = PVR_BLEND_DESTCOLOR;
        cxt->blend.dst = PVR_BLEND_DESTCOLOR;
        break;
    default:    /* normal y mitad: premultiplicado */
        cxt->blend.src = PVR_BLEND_ONE;
        cxt->blend.dst = PVR_BLEND_INVSRCALPHA;
        break;
    }
}

/* Una pasada por lista del PVR (video.c las llama en orden OP, TR, PT). Cada orden tiene una profundidad creciente
   segun el orden de pintado (el mismo que antes): lo opaco (baldosas sin huecos) va a OP y lo de huecos binarios
   (sprites normales y baldosas con huecos) a PT, que no mezclan; lo translucido (mezclas) a TR comparando contra esa
   profundidad (queda oculto donde hay algo opaco POSTERIOR y se ve sobre lo anterior). El PVR solo sombrea lo visible
   de OP/PT, asi que el solape de capas deja de costar relleno. */
void dc_spr_draw_list(int list, float scale, float sx0, float sy0, float bright)
{
    int i, k;
    pvr_poly_cxt_t cxt;
    pvr_poly_hdr_t hdr;
    pvr_dr_state_t dr;
    tex_entry *cur_t = (tex_entry *)1;
    int cur_mode = -1, cur_tex = -1, cur_bank = -2, cur_point = -1;
    static int legacy = -1;     /* data/dclegacy.txt: dibujo antiguo (todo translucido, orden de envio, sin profundidad) */
    if(legacy < 0) legacy = testpackfile("data/dclegacy.txt", packfile) >= 0;
    if(legacy && list != PVR_LIST_TR_POLY) return;
    pvr_dr_init(&dr);
    for(i = 0; i < ncmds; i++)
    {
        cmd_t *c = &cmds[i];
        unsigned a8, r, g, b;
        float f;
        float z = legacy ? 1.0f : 0.01f + (float)i * 0.001f;
        if(c->type == C_LAYER)
        {
            dc_layers_set_pass(legacy ? -1 : list, z);
            dc_layer_draw_item(c->layer, scale, sx0, sy0, bright);
            dc_layers_set_pass(-1, 1.0f);
            cur_t = (tex_entry *)1; cur_mode = -1; cur_tex = -1;
            if(list == PVR_LIST_OP_POLY || legacy) fc.layers++;
            continue;
        }
        if(c->textured && (!c->t || !c->t->used)) continue;
        if(!legacy && list != PVR_LIST_TR_POLY) continue;     /* los sprites siguen en la lista translucida */
        {
            /* depuracion (data/dcprof.txt): quads de sprite que cubren mas de 60000 px de pantalla */
            extern int dc_profile;
            static int big_n = 0;
            float ar = fabsf((c->x[1] - c->x[0]) * (c->y[2] - c->y[0])) * scale * scale;
            if(dc_profile && ar > 60000.0f && big_n < 40)
            {
                big_n++;
                printf("[quad grande] cmd %d area %.0f modo %d texturizado %d fmt %d col %06X banco %d x %.0f..%.0f y %.0f..%.0f\n", i, ar,
                       c->mode, c->textured, c->t ? (c->t->fmt & 3) : -1, c->col, c->bank, c->x[0], c->x[1], c->y[0], c->y[2]);
            }
        }
        /* textura imposible para el PVR (lado que no es potencia de 2, o mayor de 1024): KOS abortaba el juego entero
           (final end3 de la dificultad normal). No se dibuja y se avisa una vez. */
        if(c->textured && (!c->t || c->t->tw < 8 || c->t->th < 8 || c->t->tw > 1024 || c->t->th > 1024 ||
                           (c->t->tw & (c->t->tw - 1)) || (c->t->th & (c->t->th - 1))))
        {
            static int bad_warn = 0;
            if(bad_warn < 5)
            {
                bad_warn++;
                printf("[textura] descartada: %dx%d fmt %d (quad x %.0f..%.0f y %.0f..%.0f)\n", c->t ? c->t->tw : -1,
                       c->t ? c->t->th : -1, c->t ? c->t->fmt : -1, c->x[0], c->x[1], c->y[0], c->y[2]);
            }
            continue;
        }
        fc.polys++;
        fc.area += (unsigned)(fabsf((c->x[1] - c->x[0]) * (c->y[2] - c->y[0])) * scale * scale);
        if(c->t != cur_t || c->mode != cur_mode || c->textured != cur_tex ||
           (c->textured && (c->bank != cur_bank || c->point != cur_point)))
        {
            if(c->textured)
            {
                int f = c->t->fmt & 3, fm;
                if(f == 1)
                    fm = PVR_TXRFMT_PAL4BPP | PVR_TXRFMT_4BPP_PAL(c->bank >= 0 ? c->bank : PREP_BANK4) | PVR_TXRFMT_TWIDDLED;
                else if(f == 2)
                    fm = PVR_TXRFMT_PAL8BPP | PVR_TXRFMT_8BPP_PAL(c->bank >= 0 ? c->bank : PREP_BANK8) | PVR_TXRFMT_TWIDDLED;
                else if(f == 3)
                    fm = PVR_TXRFMT_ARGB1555 | PVR_TXRFMT_VQ_ENABLE | PVR_TXRFMT_TWIDDLED;
                else
                    fm = PVR_TXRFMT_ARGB1555 | PVR_TXRFMT_NONTWIDDLED;
                pvr_poly_cxt_txr(&cxt, list, fm, c->t->tw, c->t->th, c->t->tex,
                                 c->point ? PVR_FILTER_NONE : PVR_FILTER_BILINEAR);
                cxt.txr.env = PVR_TXRENV_MODULATEALPHA;
                cxt.txr.uv_clamp = PVR_UVCLAMP_UV;
            }
            else
            {
                pvr_poly_cxt_col(&cxt, PVR_LIST_TR_POLY);
            }
            if(list == PVR_LIST_PT_POLY)
            {
                cxt.depth.comparison = PVR_DEPTHCMP_GREATER;
                cxt.depth.write = PVR_DEPTHWRITE_ENABLE;
                cxt.gen.culling = PVR_CULLING_NONE;
            }
            else
            {
                set_blend(&cxt, c->mode);
                if(legacy) cxt.depth.comparison = PVR_DEPTHCMP_ALWAYS;
            }
            pvr_poly_compile(&hdr, &cxt);
            pvr_prim(&hdr, sizeof(hdr));
            cur_t = c->t; cur_mode = c->mode; cur_tex = c->textured; cur_bank = c->bank; cur_point = c->point;
        }
        /* color del vertice: 0x00BBGGRR del motor; premultiplicado por alfa en modos normal/mitad */
        a8 = (c->mode == 1) ? 128 : 255;
        f = bright * ((c->mode <= 1) ? a8 / 255.0f : 1.0f);
        r = (unsigned)((c->col & 0xFF) * f);
        g = (unsigned)(((c->col >> 8) & 0xFF) * f);
        b = (unsigned)(((c->col >> 16) & 0xFF) * f);
        if(!c->textured && c->mode <= 1) a8 = (c->mode == 1) ? 128 : 255;
        {
            /* envio directo al TA (pvr_dr): el vertice se escribe en la cola de escritura, sin copia intermedia */
            uint32 argb = (a8 << 24) | (r << 16) | (g << 8) | b;
            for(k = 0; k < 4; k++)
            {
                pvr_vertex_t *pv = pvr_dr_target(dr);
                pv->flags = (k == 3) ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
                pv->x = sx0 + c->x[k] * scale;
                pv->y = sy0 + c->y[k] * scale;
                pv->z = z;
                pv->u = c->u[k];
                pv->v = c->v[k];
                pv->argb = argb;
                pv->oargb = 0;
                pvr_dr_commit(pv);
            }
        }
    }
}
