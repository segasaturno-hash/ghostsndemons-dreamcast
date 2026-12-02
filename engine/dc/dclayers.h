/*
 * Dreamcast: capas de nivel (fondos, panels, fglayers) como texturas PAL8 del PVR.
 * Las imagenes se trocean en baldosas de 64x64 (62 utiles + 1 px de borde para el
 * filtro bilineal), se descartan las vacias y las repetidas, y se guardan en atlas
 * de 512x512 en VRAM. Las paletas de todas las capas se unen en los 4 bancos de 256.
 */
#ifndef DCLAYERS_H
#define DCLAYERS_H

#define DC_LAYER_MAGIC ((int)0x64636c79)   /* 'dcly' */
/* color de "aqui no hay nada" en la pantalla de software (32 bits, 0x00BBGGRR) */
#define DC_SCREEN_KEY 0x7F00FE01u

struct s_screen_dc;

/* carga una capa; transparent: el indice 0 es transparente. NULL si no se puede
   (el motor usa entonces su camino normal) */
void *dc_layer_load(char *filename, int transparent, int neon, int *width, int *height);
/* crea una capa a partir de un s_screen PIXEL_x8 ya cargado (el 'background') */
void *dc_layer_from_screen(void *screen, int transparent);
int dc_layer_is(void *handle);
/* libera todas las capas (al descargar el nivel) */
void dc_layers_reset(void);
int dc_layers_loaded(void);

/* cola de dibujo de cada cuadro */
void dc_layers_frame_begin(void);
void dc_layers_set_neon(int neon_count);
void dc_layer_queue(void *handle, int x, int y, int z, int xrep, int yrep, int xspan, int yspan,
                    int alpha, int neon, int vpx, int vpy, int vpw, int vph);
int dc_layers_queued(void);
void dc_fill_screen_key(void *vscreen);

/* video.c: dibuja la cola (below=1: capas bajo la pantalla de software) */
void dc_layers_draw(int below, float scale, float x0, float y0, float bright);
int dc_layers_qcount(void);
int dc_layers_qz(int i);
void dc_layer_draw_item(int i, float scale, float x0, float y0, float bright);
/* pasada de dibujo por listas del PVR: list = PVR_LIST_OP_POLY / PT_POLY / TR_POLY, z = profundidad de la capa
   (orden de pintado); list < 0 = ruta antigua (todo translucido, sin profundidad) */
void dc_layers_set_pass(int list, float z);
void dc_layers_update_palette(void);
int dc_layers_banks_used(void);
void dc_layers_pvr_ready(void);

void dc_set_color_correction(int gm, int br);
float dc_get_brightness(void);

#endif
