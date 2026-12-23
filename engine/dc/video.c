/*
 * OpenBOR - http://www.LavaLit.com
 * -----------------------------------------------------------------------
 * Licensed under the BSD license, see LICENSE in OpenBOR root for details.
 *
 * Copyright (c) 2004 - 2009 OpenBOR Team
 *
 * Dreamcast: video directo al PVR con KOS 2.x (sin SDL).
 * El motor dibuja por software en un s_screen; cada cuadro se convierte a RGB565,
 * se sube a una textura no entrelazada en VRAM y se dibuja escalada a 640x480
 * conservando la proporcion.
 */

#include <kos.h>
#include <malloc.h>
#include <unistd.h>
#include <dc/pvr.h>
#include "types.h"
#include "video.h"
#include "vga.h"
#include "screen.h"
#include "openbor.h"
#include "filecache.h"
#include "dclayers.h"
#include "dcsprites.h"

static int width = 0, height = 0, bpp = 0;
static int tex_w = 0, tex_h = 0;
static pvr_ptr_t tex = NULL;
static pvr_poly_hdr_t hdr;
static pvr_poly_hdr_t hdr_key;          /* modo capas: ARGB1555 translucido */
static float dst_scale = 1.0f;
static uint16 *convbuf = NULL;          /* RGB565, tex_w x height, alineado a 32 */
static uint16 pal565[256];              /* paleta para el modo de 8 bits */
static float dst_x0, dst_y0, dst_x1, dst_y1;
static int pvr_ready = 0;

static void dc_pvr_init_once(void)
{
    if(!pvr_ready)
    {
        /* translucidos sin autoordenar: se pintan en el orden en que se envian */
        pvr_init_params_t params = {
            { PVR_BINSIZE_16, PVR_BINSIZE_0, PVR_BINSIZE_32, PVR_BINSIZE_0, PVR_BINSIZE_0 },
            512 * 1024, 0, 0, 1, 0, 0
        };
        pvr_init(&params);
        pvr_set_bg_color(0.0f, 0.0f, 0.0f);
        pvr_ready = 1;
        dc_layers_pvr_ready();
    }
}

/* Reserva VRAM con el gestor del PVR (para la cache del pak de filecache.c:
   en 2009 iba en una direccion fija, 0xA5500000, que ahora pisaria las texturas) */
void *dc_vram_alloc(unsigned int size)
{
    dc_pvr_init_once();
    return (void *)pvr_mem_malloc(size);
}

static int pow2(int v)
{
    int p = 8;
    while(p < v) p <<= 1;
    return p;
}

static void video_free(void)
{
    if(tex) { pvr_mem_free(tex); tex = NULL; }
    if(convbuf) { free(convbuf); convbuf = NULL; }
}

int video_set_mode(s_videomodes videomodes)
{
    pvr_poly_cxt_t cxt;
    float sx, sy, s;

    dc_pvr_init_once();

    bpp = videomodes.pixel;
    width = videomodes.hRes;
    height = videomodes.vRes;
    if(width <= 0 || height <= 0) return 0;

    video_free();
    tex_w = pow2(width);
    tex_h = pow2(height);
    if(tex_w > 1024 || tex_h > 1024) return 0;

    tex = pvr_mem_malloc(tex_w * tex_h * 2);
    /* una sola fila (antes la pantalla entera, 278 KB): cada fila se convierte y se sube al momento */
    convbuf = memalign(32, tex_w * 2);
    if(!tex || !convbuf) { video_free(); return 0; }
    memset(convbuf, 0, tex_w * 2);

    pvr_poly_cxt_txr(&cxt, PVR_LIST_OP_POLY, PVR_TXRFMT_RGB565 | PVR_TXRFMT_NONTWIDDLED,
                     tex_w, tex_h, tex, PVR_FILTER_BILINEAR);
    pvr_poly_compile(&hdr, &cxt);

    pvr_poly_cxt_txr(&cxt, PVR_LIST_TR_POLY, PVR_TXRFMT_ARGB1555 | PVR_TXRFMT_NONTWIDDLED,
                     tex_w, tex_h, tex, PVR_FILTER_BILINEAR);
    cxt.depth.comparison = PVR_DEPTHCMP_ALWAYS;
    cxt.depth.write = PVR_DEPTHWRITE_DISABLE;
    cxt.txr.env = PVR_TXRENV_MODULATEALPHA;
    cxt.blend.src = PVR_BLEND_ONE;              /* transparente = 0x0000: premultiplicado */
    cxt.blend.dst = PVR_BLEND_INVSRCALPHA;
    pvr_poly_compile(&hdr_key, &cxt);

    /* escalar a 640x480 conservando la proporcion */
    sx = 640.0f / width;
    sy = 480.0f / height;
    s = sx < sy ? sx : sy;
    dst_scale = s;
    dst_x0 = (640.0f - width * s) / 2.0f;
    dst_y0 = (480.0f - height * s) / 2.0f;
    dst_x1 = dst_x0 + width * s;
    dst_y1 = dst_y0 + height * s;

    video_clearscreen();
    return 1;
}

static void convert(s_screen *src)
{
    int x, y;
    int w = width < src->width ? width : src->width;
    int h = height < src->height ? height : src->height;

    for(y = 0; y < h; y++)
    {
        uint16 *d = convbuf;
        if(bpp == 1)
        {
            const unsigned char *s = (const unsigned char *)src->data + y * src->width;
            for(x = 0; x < w; x++) d[x] = pal565[s[x]];
        }
        else if(bpp == 2)
        {
            /* motor: azul en bits altos (BGR565) -> RGB565 */
            const uint16 *s = (const uint16 *)src->data + y * src->width;
            for(x = 0; x < w; x++)
            {
                uint16 c = s[x];
                d[x] = (uint16)(((c & 0x1F) << 11) | (c & 0x07E0) | (c >> 11));
            }
        }
        else
        {
            /* motor: 0x00BBGGRR -> RGB565 */
            const uint32 *s = (const uint32 *)src->data + y * src->width;
            for(x = 0; x < w; x++)
            {
                uint32 c = s[x];
                d[x] = (uint16)(((c & 0xF8) << 8) | ((c >> 5) & 0x07E0) | ((c >> 19) & 0x1F));
            }
        }
        pvr_txr_load(convbuf, (unsigned char *)tex + y * tex_w * 2, tex_w * 2);
    }
}

/* modo capas: 0x00BBGGRR -> ARGB1555; el color clave queda transparente (0x0000) */
static void convert_key(s_screen *src)
{
    int x, y;
    int w = width < src->width ? width : src->width;
    int h = height < src->height ? height : src->height;
    for(y = 0; y < h; y++)
    {
        uint16 *d = convbuf;
        const uint32 *s = (const uint32 *)src->data + y * src->width;
        for(x = 0; x < w; x++)
        {
            uint32 c = s[x];
            d[x] = (c == DC_SCREEN_KEY) ? 0 :
                   (uint16)(0x8000 | ((c & 0xF8) << 7) | ((c >> 6) & 0x03E0) | ((c >> 19) & 0x1F));
        }
        pvr_txr_load(convbuf, (unsigned char *)tex + y * tex_w * 2, tex_w * 2);
    }
}

static void screen_quad(pvr_poly_hdr_t *h, uint32 col)
{
    pvr_vertex_t v;
    float u1 = (float)width / tex_w;
    float v1 = (float)height / tex_h;

    pvr_prim(h, sizeof(*h));
    v.argb = col; v.oargb = 0; v.z = 1.0f;
    v.flags = PVR_CMD_VERTEX;
    v.x = dst_x0; v.y = dst_y0; v.u = 0.0f; v.v = 0.0f; pvr_prim(&v, sizeof(v));
    v.x = dst_x1; v.y = dst_y0; v.u = u1;   v.v = 0.0f; pvr_prim(&v, sizeof(v));
    v.x = dst_x0; v.y = dst_y1; v.u = 0.0f; v.v = v1;   pvr_prim(&v, sizeof(v));
    v.flags = PVR_CMD_VERTEX_EOL;
    v.x = dst_x1; v.y = dst_y1; v.u = u1;   v.v = v1;   pvr_prim(&v, sizeof(v));
}

static uint32 bright_col(void)
{
    uint32 c = (uint32)(dc_get_brightness() * 255.0f);
    return 0xFF000000 | (c << 16) | (c << 8) | c;
}

static void draw(void)
{
    pvr_wait_ready();
    pvr_scene_begin();
    pvr_list_begin(PVR_LIST_OP_POLY);
    screen_quad(&hdr, bright_col());
    pvr_list_finish();
    pvr_scene_finish();
}

static void draw_layered(void)
{
    float b = dc_get_brightness();
    pvr_wait_ready();
    dc_layers_update_palette();
    pvr_scene_begin();
    pvr_list_begin(PVR_LIST_TR_POLY);
    dc_layers_draw(1, dst_scale, dst_x0, dst_y0, b);
    screen_quad(&hdr_key, bright_col());
    dc_layers_draw(0, dst_scale, dst_x0, dst_y0, b);
    pvr_list_finish();
    pvr_scene_finish();
}

/* perfil por fases (us acumulados en el segundo actual): 0 logica, 1 dibujo software,
   2 conversion+subida, 3 espera al PVR */
static uint64 prof_t[5], prof_prev0;
static uint64 prof_acc[6], prof_show[6];   /* 4 musica, 5 cuadro completo */
void dc_prof_mark(int slot)
{
    uint64 now = timer_us_gettime64();
    if(slot == 0)
    {
        if(prof_prev0)
        {
            prof_acc[5] += now - prof_prev0;
            /* registro de cuadros: logica y dibujo son los del cuadro que acaba */
            dc_frame_end((unsigned)(now - prof_prev0),
                         prof_t[1] > prof_t[0] ? (unsigned)(prof_t[1] - prof_t[0]) : 0,
                         prof_t[2] > prof_t[1] ? (unsigned)(prof_t[2] - prof_t[1]) : 0);
        }
        prof_prev0 = now;
    }
    prof_t[slot] = now;
    if(slot == 2)
    {
        prof_acc[0] += prof_t[1] - prof_t[0];
        prof_acc[1] += prof_t[2] - prof_t[1];
    }
    if(slot == 4)
    {
        prof_acc[4] += prof_t[4] - prof_t[3];
    }
}

/* contador siempre visible: FPS reales (cuadros enviados al PVR por segundo), RAM y VRAM */
extern int startup_done;
void screen_printf(s_screen *screen, int x, int y, int which, char *format, ...);
#if defined(DC_RELEASE) || defined(DC_NOSTATS)
#define DC_STATS 0     /* publicacion: sin contador de fps/RAM en pantalla */
#else
#define DC_STATS 1
#endif
static int stats_changed = 1;   /* los numeros del contador han cambiado (una vez por segundo): hay que redibujarlo */
static int stats_nocount = 0;   /* solo pintar el texto, sin contar otro cuadro */
static void stats_overlay(s_screen *src)
{
    static uint64 t0 = 0;
    static int frames = 0, fps = 0;
    static int used_kb = 0, free_kb = 0, vram_kb = 0;
    uint64 now = timer_ms_gettime64();
    if(!stats_nocount) frames++;
    if(t0 == 0) t0 = now;
    if(!stats_nocount && now - t0 >= 1000)
    {
        stats_changed = 1;
        struct mallinfo mi = mallinfo();
        unsigned int brk = (unsigned int)sbrk(0);
        fps = (int)(frames * 1000 / (now - t0));
        {
            int k;
            for(k = 0; k < 6; k++)
            {
                prof_show[k] = frames ? prof_acc[k] / frames : 0;
                prof_acc[k] = 0;
            }
        }
        frames = 0;
        t0 = now;
        used_kb = mi.uordblks / 1024;
        free_kb = (int)((0x8CFF0000u - brk) + mi.fordblks) / 1024;
        vram_kb = (int)(pvr_mem_available() / 1024);
    }
    if(startup_done && src)
    {
        screen_printf(src, 2, 2, 0, "FPS %d  RAM %d.%d MB usada %d KB libre  VRAM %d KB libre",
                      fps, used_kb / 1024, (used_kb % 1024) * 10 / 1024, free_kb, vram_kb);
        screen_printf(src, 2, 12, 0, "ms: logica %d dibujo %d conversion %d PVR %d musica %d cuadro %d",
                      (int)(prof_show[0] / 1000), (int)(prof_show[1] / 1000),
                      (int)(prof_show[2] / 1000), (int)(prof_show[3] / 1000),
                      (int)(prof_show[4] / 1000), (int)(prof_show[5] / 1000));
    }
}

/* modo PVR: el contador va en su propia textura pequena (no ensucia la pantalla de software) */
#define STAT_H 24
static s_screen *stat_scr = NULL;
static pvr_ptr_t stat_tex = NULL;
static int stat_tw = 0;
static pvr_poly_hdr_t stat_hdr;
static void stats_pvr(void)
{
    int x, y, dirty = dc_overlay_dirty;
    if(!stat_scr)
    {
        pvr_poly_cxt_t cxt;
        stat_scr = allocscreen(width, STAT_H, PIXEL_32);
        stat_tw = tex_w;
        stat_tex = pvr_mem_malloc(stat_tw * 32 * 2);
        if(!stat_scr || !stat_tex) return;
        pvr_poly_cxt_txr(&cxt, PVR_LIST_TR_POLY, PVR_TXRFMT_ARGB1555 | PVR_TXRFMT_NONTWIDDLED,
                         stat_tw, 32, stat_tex, PVR_FILTER_BILINEAR);
        cxt.depth.comparison = PVR_DEPTHCMP_ALWAYS;
        cxt.depth.write = PVR_DEPTHWRITE_DISABLE;
        cxt.txr.env = PVR_TXRENV_MODULATEALPHA;
        cxt.blend.src = PVR_BLEND_ONE;
        cxt.blend.dst = PVR_BLEND_INVSRCALPHA;
        pvr_poly_compile(&stat_hdr, &cxt);
    }
    {
        /* el texto solo cambia una vez por segundo: redibujarlo, convertirlo y subirlo en cada cuadro costaba 1,8 ms por cuadro */
        static int was_started = -1;
        stats_overlay(NULL);            /* cuenta el cuadro y, cada segundo, renueva los numeros */
        if(!stats_changed && was_started == startup_done) return;
        stats_changed = 0;
        was_started = startup_done;
    }
    {
        uint32 *p = (uint32 *)stat_scr->data;
        int n = stat_scr->width * stat_scr->height;
        while(n--) *p++ = DC_SCREEN_KEY;
    }
    stats_nocount = 1;
    stats_overlay(stat_scr);
    stats_nocount = 0;
    dc_overlay_dirty = dirty;       /* screen_printf lo marca; aqui no cuenta */
    for(y = 0; y < STAT_H; y++)
    {
        uint16 *d = convbuf;
        const uint32 *s = (const uint32 *)stat_scr->data + y * stat_scr->width;
        for(x = 0; x < width; x++)
        {
            uint32 c = s[x];
            d[x] = (c == DC_SCREEN_KEY) ? 0 :
                   (uint16)(0x8000 | ((c & 0xF8) << 7) | ((c >> 6) & 0x03E0) | ((c >> 19) & 0x1F));
        }
        pvr_txr_load(convbuf, (unsigned char *)stat_tex + y * stat_tw * 2, stat_tw * 2);
    }
}

static void stat_quad(void)
{
    pvr_vertex_t v;
    float x1 = dst_x0 + width * dst_scale, y1 = dst_y0 + STAT_H * dst_scale;
    float u1 = (float)width / stat_tw, v1 = (float)STAT_H / 32;
    if(!stat_tex) return;
    pvr_prim(&stat_hdr, sizeof(stat_hdr));
    v.argb = 0xFFFFFFFF; v.oargb = 0; v.z = 1.0f;
    v.flags = PVR_CMD_VERTEX;
    v.x = dst_x0; v.y = dst_y0; v.u = 0; v.v = 0; pvr_prim(&v, sizeof(v));
    v.x = x1;     v.y = dst_y0; v.u = u1; v.v = 0; pvr_prim(&v, sizeof(v));
    v.x = dst_x0; v.y = y1;     v.u = 0; v.v = v1; pvr_prim(&v, sizeof(v));
    v.flags = PVR_CMD_VERTEX_EOL;
    v.x = x1;     v.y = y1;     v.u = u1; v.v = v1; pvr_prim(&v, sizeof(v));
}

unsigned dc_vid_us = 0, dc_vwait_us = 0;      /* registro de cuadros: video_copy_screen y su espera */
unsigned dc_vconv_us = 0, dc_vlist_us = 0, dc_vdirty_n = 0;   /* acumulados entre volcados */
unsigned dc_vpart_us[5];        /* paletas, abrir escena, lista opaca, lista translucida, cerrar escena */
static int video_copy_screen_real(s_screen *src);
int video_copy_screen(s_screen *src)
{
    uint64 t0 = timer_us_gettime64();
    int r = video_copy_screen_real(src);
    dc_vid_us += (unsigned)(timer_us_gettime64() - t0);
    return r;
}
static int video_copy_screen_real(s_screen *src)
{
    filecache_process();
    if(!tex || !src) return 0;
    if(bpp == 4 && dc_spr_frame_ready())
    {
        /* todo por PVR: capas + sprites en orden; la pantalla de software solo si tiene algo */
        uint64 a = timer_us_gettime64(), b, c;
        int dirty = dc_overlay_dirty;
        float br = dc_get_brightness();
        if(dirty) convert_key(src);
        b = timer_us_gettime64();
        pvr_wait_ready();
        c = timer_us_gettime64();
        dc_vwait_us += (unsigned)(c - b);
        if(DC_STATS) stats_pvr();
        prof_acc[2] += b - a;
        prof_acc[3] += c - b;
        {
        uint64 m1, m2, m3, m4;
        dc_layers_update_palette();
        dc_spr_apply_palettes();        /* bancos de los sprites nativos de este cuadro */
        m1 = timer_us_gettime64();
        pvr_scene_begin();
        /* listas en el orden que pide el TA: OP, TR, PT (el PVR las pinta OP, PT, TR) */
        pvr_list_begin(PVR_LIST_OP_POLY);
        m2 = timer_us_gettime64();
        dc_spr_draw_list(PVR_LIST_OP_POLY, dst_scale, dst_x0, dst_y0, br);
        pvr_list_finish();
        m3 = timer_us_gettime64();
        pvr_list_begin(PVR_LIST_TR_POLY);
        dc_spr_draw_list(PVR_LIST_TR_POLY, dst_scale, dst_x0, dst_y0, br);
        if(dirty) screen_quad(&hdr_key, bright_col());
        if(DC_STATS && startup_done) stat_quad();
        pvr_list_finish();
        m4 = timer_us_gettime64();
        pvr_scene_finish();
        {
            /* medida: reparto de video_copy_screen (conversion de la pantalla de software / envio de listas al PVR) */
            uint64 e = timer_us_gettime64();
            dc_vconv_us += (unsigned)(b - a);
            dc_vlist_us += (unsigned)(e - c);
            dc_vdirty_n += dirty ? 1 : 0;
            dc_vpart_us[0] += (unsigned)(m1 - c);
            dc_vpart_us[1] += (unsigned)(m2 - m1);
            dc_vpart_us[2] += (unsigned)(m3 - m2);
            dc_vpart_us[3] += (unsigned)(m4 - m3);
            dc_vpart_us[4] += (unsigned)(e - m4);
        }
        }
        return 1;
    }
    if(DC_STATS) stats_overlay(src);
    {
        uint64 a = timer_us_gettime64(), b, c;
        int layered = (bpp == 4 && dc_layers_queued());
        if(layered) convert_key(src);
        else convert(src);
        b = timer_us_gettime64();
        pvr_wait_ready();
        c = timer_us_gettime64();
        prof_acc[2] += b - a;
        prof_acc[3] += c - b;
        if(layered) draw_layered();
        else draw();
    }
    return 1;
}

void video_clearscreen()
{
    if(!tex) return;
    {
        int y;
        memset(convbuf, 0, tex_w * 2);
        for(y = 0; y < height; y++)
            pvr_txr_load(convbuf, (unsigned char *)tex + y * tex_w * 2, tex_w * 2);
    }
}

void vga_setpalette(unsigned char *palette)
{
    int i;
    const unsigned char *p = (const unsigned char *)palette;
    for(i = 0; i < 256; i++, p += 3)
        pal565[i] = (uint16)(((p[0] & 0xF8) << 8) | ((p[1] & 0xFC) << 3) | (p[2] >> 3));
}

void video_fullscreen_flip()
{
}

void vga_vwait(void)
{
}
