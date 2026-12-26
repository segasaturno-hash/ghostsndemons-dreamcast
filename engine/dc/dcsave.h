#ifndef DCSAVE_H
#define DCSAVE_H

#define DCS_MAX_SETS 8
#define DCS_BLOB     1400   /* opciones + puntuaciones del motor (se comprueba al compilar en openbor.c) */

int dcsave_get_settings(void *dst, unsigned size);              /* 1 si habia opciones guardadas validas */
void dcsave_put_settings(const void *src, unsigned size);
int dcsave_get_scores(void *dst, unsigned size);
void dcsave_put_scores(const void *src, unsigned size, unsigned set_size);
unsigned dcsave_get_done(int set);                              /* veces terminada cada dificultad */
void dcsave_put_done(int set, unsigned times);
void dcsave_flush(void);
#define DCS_KEYVER 1    /* version del reparto de botones de fabrica: al subirla, los botones guardados se descartan una vez */
int dcsave_keys_current(void);                                  /* 1 si los botones guardados son de este reparto */

#endif
