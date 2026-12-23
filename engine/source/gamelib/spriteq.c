/*
 * OpenBOR - http://www.chronocrash.com
 * -----------------------------------------------------------------------
 * All rights reserved, see LICENSE in OpenBOR root for details.
 *
 * Copyright (c) 2004 - 2014 OpenBOR Team
 */

// Sprite queueing and sorting

#include <stdio.h>
#include "types.h"
#include "screen.h"
#include "sprite.h"
#include "draw.h"
#include "globals.h"
// This should be enough for most games...
// But bear in mind that text is also composed of sprites!
#define			MAXQSPRITES		500

#define         SQT_SPRITE      0
#define         SQT_DOT         1
#define         SQT_LINE        2
#define         SQT_BOX         3
#define         SQT_CIRCLE      4
#define         SQT_SHADOW      5 //current unused, use common sprite method instead
#define         SQT_SCREEN      6

#define         SQ_MAX_PARAMS   3


typedef struct
{
    int		x;
    int		y;
    int	    z;
    int    sortid;
    void  *frame;
    s_drawmethod drawmethod;
    int     params[SQ_MAX_PARAMS];
    int     type;
} qstruct;

static qstruct queue[MAXQSPRITES];
static qstruct *order[MAXQSPRITES];

static int spritequeue_len = 0;
static int spriteq_old_len = 0;
static int spriteq_locked = 0;

void spriteq_add_frame(int x, int y, int z, s_sprite *frame, s_drawmethod *pdrawmethod, int sortid)
{
    if(frame == NULL)
    {
        return;
    }
    if(spritequeue_len >= MAXQSPRITES)
    {
        return;
    }
    queue[spritequeue_len].type = SQT_SPRITE;
    queue[spritequeue_len].x = x;
    queue[spritequeue_len].y = y;
    queue[spritequeue_len].z = z;
    queue[spritequeue_len].sortid = sortid;
    queue[spritequeue_len].frame = frame;
    if(pdrawmethod)
    {
        queue[spritequeue_len].drawmethod = *pdrawmethod;
    }
    else
    {
        queue[spritequeue_len].drawmethod.flag = 0;
    }
    queue[spritequeue_len].params[0] = 0; // determin if the sprite's center should be readjusted;
    order[spritequeue_len] = &queue[spritequeue_len];
    ++spritequeue_len;
}

void spriteq_add_sprite(int x, int y, int z, int id, s_drawmethod *pdrawmethod, int sortid)
{
    extern s_sprite_map *sprite_map;
    s_sprite *loadsprite2(char * filename, int * width, int * height);
    s_sprite *frame = sprite_map[id].node->sprite;
    if(frame == NULL)
    {
        sprite_map[id].node->sprite = frame = loadsprite2(sprite_map[id].node->filename, NULL, NULL);
    }
    if(spritequeue_len >= MAXQSPRITES)
    {
        return;
    }
    queue[spritequeue_len].type = SQT_SPRITE;
    queue[spritequeue_len].x = x;
    queue[spritequeue_len].y = y;
    queue[spritequeue_len].z = z;
    queue[spritequeue_len].sortid = sortid;
    queue[spritequeue_len].frame = frame;
    if(pdrawmethod)
    {
        queue[spritequeue_len].drawmethod = *pdrawmethod;
    }
    else
    {
        queue[spritequeue_len].drawmethod.flag = 0;
    }
    queue[spritequeue_len].params[0] = 1; // determin if the sprite's center should be readjusted;
    queue[spritequeue_len].params[1] = sprite_map[id].centerx; // centerx
    queue[spritequeue_len].params[2] = sprite_map[id].centery; // centery
    order[spritequeue_len] = &queue[spritequeue_len];
    ++spritequeue_len;
}

void spriteq_add_screen(int x, int y, int z, s_screen *ps, s_drawmethod *pdrawmethod, int sortid)
{
    if(spritequeue_len >= MAXQSPRITES)
    {
        return;
    }
    if(ps == NULL)
    {
        return;
    }
    queue[spritequeue_len].type = SQT_SCREEN;
    queue[spritequeue_len].x = x;
    queue[spritequeue_len].y = y;
    queue[spritequeue_len].z = z;
    queue[spritequeue_len].sortid = sortid;
    queue[spritequeue_len].frame = ps;
    if(pdrawmethod)
    {
        queue[spritequeue_len].drawmethod = *pdrawmethod;
    }
    else
    {
        queue[spritequeue_len].drawmethod.flag = 0;
    }
    order[spritequeue_len] = &queue[spritequeue_len];
    ++spritequeue_len;
}

void spriteq_add_dot(int sx, int sy, int z, int colour, s_drawmethod *pdrawmethod)
{
    if(spritequeue_len >= MAXQSPRITES)
    {
        return;
    }
    queue[spritequeue_len].type = SQT_DOT;
    queue[spritequeue_len].x = sx;
    queue[spritequeue_len].y = sy;
    queue[spritequeue_len].z = z;
    queue[spritequeue_len].sortid = 0;
    queue[spritequeue_len].params[0] = colour;
    queue[spritequeue_len].frame = NULL;
    if(pdrawmethod)
    {
        queue[spritequeue_len].drawmethod = *pdrawmethod;
    }
    else
    {
        queue[spritequeue_len].drawmethod.flag = 0;
    }
    order[spritequeue_len] = &queue[spritequeue_len];
    ++spritequeue_len;
}

void spriteq_add_line(int sx, int sy, int ex, int ey, int z, int colour, s_drawmethod *pdrawmethod)
{
    if(spritequeue_len >= MAXQSPRITES)
    {
        return;
    }
    queue[spritequeue_len].type = SQT_LINE;
    queue[spritequeue_len].x = sx;
    queue[spritequeue_len].y = sy;
    queue[spritequeue_len].params[0] = colour;
    queue[spritequeue_len].params[1] = ex;
    queue[spritequeue_len].params[2] = ey;
    queue[spritequeue_len].z = z;
    queue[spritequeue_len].sortid = 0;
    queue[spritequeue_len].frame = NULL;
    if(pdrawmethod)
    {
        queue[spritequeue_len].drawmethod = *pdrawmethod;
    }
    else
    {
        queue[spritequeue_len].drawmethod.flag = 0;
    }
    order[spritequeue_len] = &queue[spritequeue_len];
    ++spritequeue_len;
}

void spriteq_add_box(int x, int y, int width, int height, int z, int colour, s_drawmethod *pdrawmethod)
{
    if(spritequeue_len >= MAXQSPRITES)
    {
        return;
    }
    queue[spritequeue_len].type = SQT_BOX;
    queue[spritequeue_len].x = x;
    queue[spritequeue_len].y = y;
    queue[spritequeue_len].params[0] = colour;
    queue[spritequeue_len].params[1] = width;
    queue[spritequeue_len].params[2] = height;
    queue[spritequeue_len].z = z;
    queue[spritequeue_len].sortid = 0;
    queue[spritequeue_len].frame = NULL;
    if(pdrawmethod)
    {
        queue[spritequeue_len].drawmethod = *pdrawmethod;
    }
    else
    {
        queue[spritequeue_len].drawmethod.flag = 0;
    }
    order[spritequeue_len] = &queue[spritequeue_len];
    ++spritequeue_len;
}


// Double sort code (sorts high and low simultaneously from 2 directions)
// Can't get much faster than this - I think
static void spriteq_sort()
{
    int i, lidx, hidx, lz, hz, start, end, lsid, hsid;
    void *tempp;

    start = 0;
    end = spritequeue_len - 1;

    while(start < end)
    {
        lidx = end;
        hidx = start;

        lz = order[lidx]->z;
        hz = order[hidx]->z;
        lsid = order[lidx]->sortid;
        hsid = order[hidx]->sortid;

        // Search for lowest and highest Z coord
        for(i = start; i <= end; i++)
        {
            if(order[i]->z < lz || (order[i]->z == lz && order[i]->sortid < lsid))
            {
                lidx = i;
                lz = order[i]->z;
                lsid = order[i]->sortid;
            }
            if(order[i]->z > hz || (order[i]->z == hz && order[i]->sortid > hsid))
            {
                hidx = i;
                hz = order[i]->z;
                hsid = order[i]->sortid;
            }
        }

        // No need to sort equal values!
        if(hz == lz && hsid == lsid)
        {
            return;
        }

        // Exchange values (low)
        tempp = order[start];
        order[start] = order[lidx];
        order[lidx] = tempp;

        // Prevent confusion:
        // This value may already have been exchanged!
        if(hidx == start)
        {
            hidx = lidx;
        }

        // Exchange values (high)
        tempp = order[end];
        order[end] = order[hidx];
        order[hidx] = tempp;

        ++start;
        --end;
    }
}

#ifdef DC
/* perfil: cada ~3 s saca por la consola los elementos mas caros de dibujar (acumulado) */
#include <kos.h>
#include "../../dc/dcsprites.h"
s_screen *dc_capture_screen = NULL;   /* pantalla cuyo dibujo se manda al PVR (vscreen en update) */
#endif
#ifdef COMPAT_SPRITE_PROF
typedef struct { void *frame; int type, w, h, alpha, flag, n, z, sx, sy, x, y; unsigned long long us; } compat_pitem;
#define COMPAT_PMAX 24
static compat_pitem compat_prof[COMPAT_PMAX];
static int compat_nprof = 0, compat_pframes = 0, compat_pitems = 0;
static unsigned long long compat_plast = 0;
static void compat_prof_add(qstruct *q, unsigned long long us)
{
    int i, w = 0, h = 0, worst = 0;
    if(q->type == SQT_SPRITE && q->frame) { w = ((s_sprite *)q->frame)->width; h = ((s_sprite *)q->frame)->height; }
    else if(q->type == SQT_SCREEN && q->frame) { w = ((s_screen *)q->frame)->width; h = ((s_screen *)q->frame)->height; }
    else if(q->type == SQT_BOX) { w = q->params[1]; h = q->params[2]; }
    for(i = 0; i < compat_nprof; i++)
    {
        if(compat_prof[i].frame == q->frame && compat_prof[i].type == q->type && compat_prof[i].w == w && compat_prof[i].h == h)
        {
            compat_prof[i].us += us; compat_prof[i].n++; return;
        }
        if(compat_prof[i].us < compat_prof[worst].us) worst = i;
    }
    if(compat_nprof < COMPAT_PMAX) i = compat_nprof++;
    else if(compat_prof[worst].us < us) i = worst;
    else return;
    compat_prof[i].frame = q->frame; compat_prof[i].type = q->type; compat_prof[i].w = w; compat_prof[i].h = h;
    compat_prof[i].alpha = q->drawmethod.flag ? q->drawmethod.alpha : 0;
    compat_prof[i].flag = q->drawmethod.flag ? ((q->drawmethod.scalex != 256 || q->drawmethod.scaley != 256) ? 1 : 0) |
                          (q->drawmethod.rotate ? 2 : 0) | (q->drawmethod.water.watermode ? 4 : 0) | (q->drawmethod.remap ? 8 : 0) : 0;
    compat_prof[i].us = us; compat_prof[i].n = 1;
    compat_prof[i].z = q->z; compat_prof[i].x = q->x; compat_prof[i].y = q->y;
    compat_prof[i].sx = q->drawmethod.flag ? q->drawmethod.scalex : 256;
    compat_prof[i].sy = q->drawmethod.flag ? q->drawmethod.scaley : 256;
}
static void compat_prof_report(void)
{
    unsigned long long now = timer_us_gettime64();
    int i, j;
    compat_pframes++;
    (void)now; (void)i; (void)j;
    return;     /* desactivado: imprimia cada 3 s por el serie en pleno juego (picos de ~70 ms) */
    if(now - compat_plast < 3000000) return;
    compat_plast = now;
    /* ordenar de mayor a menor */
    for(i = 0; i < compat_nprof; i++)
        for(j = i + 1; j < compat_nprof; j++)
            if(compat_prof[j].us > compat_prof[i].us) { compat_pitem t = compat_prof[i]; compat_prof[i] = compat_prof[j]; compat_prof[j] = t; }
    printf("[dibujo] %d cuadros, %d elementos/cuadro. Los mas caros (ms/cuadro):\n", compat_pframes, compat_pitems / (compat_pframes ? compat_pframes : 1));
    for(i = 0; i < compat_nprof && i < 8; i++)
        printf("   tipo %d %dx%d alpha %d flags %d z %d escala %d/%d pos %d,%d: %d.%d ms (%d veces/cuadro)\n", compat_prof[i].type, compat_prof[i].w, compat_prof[i].h,
               compat_prof[i].alpha, compat_prof[i].flag, compat_prof[i].z, compat_prof[i].sx, compat_prof[i].sy, compat_prof[i].x, compat_prof[i].y,
               (int)(compat_prof[i].us / compat_pframes / 1000), (int)(compat_prof[i].us / compat_pframes / 100 % 10),
               compat_prof[i].n / compat_pframes);
    compat_nprof = 0; compat_pframes = 0; compat_pitems = 0;
}
#endif

// newonly is 1 means don't draw locked sprites
void spriteq_draw(s_screen *screen, int newonly, int minz, int maxz, int dx, int dy)
{
    int i, x, y;
#ifdef COMPAT_SPRITE_PROF
    unsigned long long compat_t0;
#endif

    spriteq_sort();

    for(i = 0; i < spritequeue_len; i++)
    {
#ifdef DC
        /* la medida por elemento (dos lecturas de reloj y una busqueda en tabla por sprite) alimentaba un informe que ya
           no se imprime: costaba un 3-4 % del cuadro con la pantalla llena. Solo con COMPAT_SPRITE_PROF. */
#ifdef COMPAT_SPRITE_PROF
        compat_t0 = timer_us_gettime64();
        compat_pitems++;
#endif
#endif
        if((newonly && spriteq_locked && order[i] < queue + spriteq_old_len) || order[i]->z < minz || order[i]->z > maxz)
        {
            continue;
        }

        x = order[i]->x + dx;
        y = order[i]->y + dy;

#ifdef DC
        if(dc_spr_capture && screen == dc_capture_screen)
        {
            switch(order[i]->type)
            {
            case SQT_SPRITE:
                if(order[i]->params[0])
                {
                    ((s_sprite *)(order[i]->frame))->centerx = order[i]->params[1];
                    ((s_sprite *)(order[i]->frame))->centery = order[i]->params[2];
                }
                dc_spr_emit_sprite(x, y, order[i]->z, order[i]->sortid, order[i]->frame, &(order[i]->drawmethod));
                break;
            case SQT_SCREEN:
                dc_spr_emit_screen(x, y, order[i]->z, order[i]->sortid, order[i]->frame, &(order[i]->drawmethod));
                break;
            case SQT_DOT:
                dc_spr_emit_box(x, y, 1, 1, order[i]->z, order[i]->params[0], &(order[i]->drawmethod));
                break;
            case SQT_LINE:
                dc_spr_emit_line(x, y, order[i]->params[1] + dx, order[i]->params[2] + dy, order[i]->z, order[i]->params[0], &(order[i]->drawmethod));
                break;
            case SQT_BOX:
                dc_spr_emit_box(x, y, order[i]->params[1], order[i]->params[2], order[i]->z, order[i]->params[0], &(order[i]->drawmethod));
                break;
            default:
                break;
            }
#ifdef COMPAT_SPRITE_PROF
            compat_prof_add(order[i], timer_us_gettime64() - compat_t0);
#endif
            continue;
        }
        dc_overlay_dirty = 1;
#endif

        switch(order[i]->type)
        {
        case SQT_SPRITE: // sprite

            if(order[i]->params[0])// determin if the sprite's center should be readjusted;
            {
                ((s_sprite *)(order[i]->frame))->centerx = order[i]->params[1];
                ((s_sprite *)(order[i]->frame))->centery = order[i]->params[2];
            }
            putsprite(x, y, order[i]->frame, screen, &(order[i]->drawmethod));
            break;
        case SQT_SCREEN: // draw a screen instead of sprite
            putscreen(screen, (s_screen *)(order[i]->frame), x, y, &(order[i]->drawmethod));
            break;
        case SQT_DOT:
            putpixel(x, y, order[i]->params[0], screen, &(order[i]->drawmethod));
            break;
        case SQT_LINE:
            putline(x, y, order[i]->params[1] + dx, order[i]->params[2] + dy, order[i]->params[0], screen, &(order[i]->drawmethod));
            break;
        case SQT_BOX:
            putbox(x, y, order[i]->params[1], order[i]->params[2], order[i]->params[0], screen, &(order[i]->drawmethod));
            break;
        default:
            continue;
        }
#ifdef COMPAT_SPRITE_PROF
        compat_prof_add(order[i], timer_us_gettime64() - compat_t0);
#endif
    }
#ifdef COMPAT_SPRITE_PROF
    compat_prof_report();
#endif
}

// UT: lock the spriteq, don't clearn old sprites
void spriteq_lock()
{
    spriteq_old_len = spritequeue_len;
    spriteq_locked = 1;
}

// don't forget to unlock the queue, or we'll have troubles
// if the sprite is unloaded for some reason
void spriteq_unlock()
{
    spriteq_locked = 0;
}

int  spriteq_islocked()
{
    return (spriteq_locked != 0);
}

void spriteq_clear()
{
    int i;
    if(spriteq_locked)
    {
        // when locked, always draw previous sprites,
        // and only clear new sprites
        spritequeue_len = spriteq_old_len;
        for(i = 0; i < spriteq_old_len; i++)
        {
            order[i] = queue + i;
        }
    }
    else
    {
        spriteq_old_len = spritequeue_len;
        spritequeue_len = 0;
    }
}




