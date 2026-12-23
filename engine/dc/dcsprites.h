/*
 * Dreamcast: la cola de sprites del motor (spriteq) se dibuja con el PVR.
 * Cada sprite (con su paleta) se convierte una vez a textura ARGB1555 y se guarda en una cache
 * de VRAM; cada cuadro se envian quads en el orden de profundidad, intercalados con las capas
 * de nivel (dclayers).
 */
#ifndef DCSPRITES_H
#define DCSPRITES_H

/* modo PVR activo para el spriteq_draw de este cuadro (lo pone update()) */
extern int dc_spr_capture;
/* la pantalla de software tiene algo dibujado encima que hay que mostrar */
extern int dc_overlay_dirty;

void dc_spr_begin_frame(void);
void dc_spr_end_frame(void);
int dc_spr_frame_ready(void);
void dc_spr_invalidate(void);
void dc_spr_flush_cache(void);

/* llamadas desde spriteq_draw (en orden) */
void dc_spr_emit_sprite(int x, int y, int z, int sortid, void *sprite, void *drawmethod);
void dc_spr_emit_screen(int x, int y, int z, int sortid, void *screen, void *drawmethod);
void dc_spr_emit_box(int x, int y, int w, int h, int z, int colour, void *drawmethod);
void dc_spr_emit_line(int x0, int y0, int x1, int y1, int z, int colour, void *drawmethod);

/* prototipo de sprites nativos del PVR (preparados en PC) */
struct spritestruct;
void dc_prep_config(void);
void dc_prep_attach(const char *filename, struct spritestruct *s, int clipl, int clipt, int srcw, int srch);
void dc_prep_release_ram(void);
void dc_prep_dump(void);

/* fase 1: sprites nativos residentes (data/dcspr.bin) y bancos de paleta por cuadro */
void dc_nat_attach(const char *filename, struct spritestruct *s, int clipl, int clipt, int stub);
int dc_nat_find(const char *filename);
void dc_nat_switch(const char *levelfile);   /* paquete de sprites propio del nivel (data/dcspr_<nivel>.bin), si lo hay */
void dc_nat_geom(int f, int *fw, int *fh, int *clipl, int *clipt);
void dc_spr_apply_palettes(void);       /* video.c, antes de pvr_scene_begin */
void dc_frame_end(unsigned frame_us, unsigned logic_us, unsigned draw_us);
void dc_frame_dump(const char *why);

/* video.c */
void dc_spr_draw_list(int list, float scale, float x0, float y0, float bright);   /* list: PVR_LIST_OP_POLY / TR_POLY / PT_POLY */

#endif
