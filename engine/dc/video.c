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
#include <dc/pvr.h>
#include "types.h"
#include "video.h"
#include "vga.h"
#include "screen.h"
#include "openbor.h"
#include "filecache.h"

static int width = 0, height = 0, bpp = 0;
static int tex_w = 0, tex_h = 0;
static pvr_ptr_t tex = NULL;
static pvr_poly_hdr_t hdr;
static uint16 *convbuf = NULL;          /* RGB565, tex_w x height, alineado a 32 */
static uint16 pal565[256];              /* paleta para el modo de 8 bits */
static float dst_x0, dst_y0, dst_x1, dst_y1;
static int pvr_ready = 0;

static void dc_pvr_init_once(void)
{
    if(!pvr_ready)
    {
        pvr_init_defaults();
        pvr_set_bg_color(0.0f, 0.0f, 0.0f);
        pvr_ready = 1;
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
    convbuf = memalign(32, tex_w * height * 2);
    if(!tex || !convbuf) { video_free(); return 0; }
    memset(convbuf, 0, tex_w * height * 2);

    pvr_poly_cxt_txr(&cxt, PVR_LIST_OP_POLY, PVR_TXRFMT_RGB565 | PVR_TXRFMT_NONTWIDDLED,
                     tex_w, tex_h, tex, PVR_FILTER_BILINEAR);
    pvr_poly_compile(&hdr, &cxt);

    /* escalar a 640x480 conservando la proporcion */
    sx = 640.0f / width;
    sy = 480.0f / height;
    s = sx < sy ? sx : sy;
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
        uint16 *d = convbuf + y * tex_w;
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
    }
}

static void draw(void)
{
    pvr_vertex_t v;
    float u1 = (float)width / tex_w;
    float v1 = (float)height / tex_h;

    pvr_wait_ready();
    pvr_scene_begin();
    pvr_list_begin(PVR_LIST_OP_POLY);
    pvr_prim(&hdr, sizeof(hdr));

    v.argb = 0xFFFFFFFF; v.oargb = 0; v.z = 1.0f;
    v.flags = PVR_CMD_VERTEX;
    v.x = dst_x0; v.y = dst_y0; v.u = 0.0f; v.v = 0.0f; pvr_prim(&v, sizeof(v));
    v.x = dst_x1; v.y = dst_y0; v.u = u1;   v.v = 0.0f; pvr_prim(&v, sizeof(v));
    v.x = dst_x0; v.y = dst_y1; v.u = 0.0f; v.v = v1;   pvr_prim(&v, sizeof(v));
    v.flags = PVR_CMD_VERTEX_EOL;
    v.x = dst_x1; v.y = dst_y1; v.u = u1;   v.v = v1;   pvr_prim(&v, sizeof(v));

    pvr_list_finish();
    pvr_scene_finish();
}

int video_copy_screen(s_screen *src)
{
    filecache_process();
    if(!tex || !src) return 0;
    convert(src);
    pvr_txr_load(convbuf, tex, tex_w * height * 2);
    draw();
    return 1;
}

void video_clearscreen()
{
    if(!tex) return;
    memset(convbuf, 0, tex_w * height * 2);
    pvr_txr_load(convbuf, tex, tex_w * height * 2);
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
