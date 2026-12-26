/*
 * Guardado en la VMU para Dreamcast: opciones, puntuaciones y veces que se ha terminado cada dificultad
 * (lo que desbloquea los modos "ifcomplete"). Todo va en UN fichero pequeno con cabecera de VMU e icono.
 *
 *  - Se lee una vez (la primera vez que el motor pide algo) y queda en memoria.
 *  - Solo se escribe cuando el contenido cambia de verdad: escribir en la VMU tarda y gasta la tarjeta.
 *  - Sin VMU, o con el fichero danado o de otra version, todo funciona como antes (valores de fabrica).
 */
#include <kos.h>
#include <dc/vmufs.h>
#include <dc/vmu_pkg.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "dcsave.h"

#define DCS_FILE   "GNDEMONS.SYS"
#define DCS_MAGIC  0x31444E47u /* "GND1" */

typedef struct
{
    unsigned magic;
    unsigned set_size, score_size;      /* tamanos de las estructuras del motor: si cambian, se descarta */
    unsigned char has_set, has_score, has_done, keyver;
    unsigned done[DCS_MAX_SETS];
    unsigned char blob[DCS_BLOB];       /* opciones y, a continuacion, puntuaciones */
} dcs_data_t;

static dcs_data_t cur, written;
static int loaded = 0, have_written = 0;

/* icono de 32x32 y 16 colores: escudo rojo con cruz blanca sobre azul oscuro */
static const char *icon_rows[32] =
{
    "................................",
    "................................",
    "....111111111111111111111111....",
    "...12222222222222222222222221...",
    "...12333333333344333333333321...",
    "...12333333333344333333333321...",
    "...12333333333344333333333321...",
    "...12333333333344333333333321...",
    "...12333333333344333333333321...",
    "...12333333333344333333333321...",
    "...12333333333344333333333321...",
    "...12344444444444444444444321...",
    "...12344444444444444444444321...",
    "...12333333333344333333333321...",
    "...12333333333344333333333321...",
    "...12333333333344333333333321...",
    "...12333333333344333333333321...",
    "....123333333334433333333321....",
    "....123333333334433333333321....",
    ".....1233333333443333333321.....",
    ".....1233333333443333333321.....",
    "......12333333344333333321......",
    ".......123333334433333321.......",
    "........1233333443333321........",
    ".........12333344333321.........",
    "..........123334433321..........",
    "...........1233443321...........",
    "............12344321............",
    ".............122221.............",
    "..............1111..............",
    "................................",
    "................................",
};

static maple_device_t *find_vmu(void)
{
    return maple_enum_type(0, MAPLE_FUNC_MEMCARD);
}

static void load_once(void)
{
    maple_device_t *dev;
    void *buf = NULL;
    int size = 0;
    vmu_pkg_t pkg;

    if(loaded) return;
    loaded = 1;
    memset(&cur, 0, sizeof(cur));
    cur.magic = DCS_MAGIC;
    if(!(dev = find_vmu()))
    {
        printf("[vmu] no hay tarjeta de memoria: no se guarda nada\n");
        return;
    }
    if(vmufs_read(dev, DCS_FILE, &buf, &size) < 0 || !buf)
    {
        printf("[vmu] sin datos guardados todavia\n");
        return;
    }
    if(vmu_pkg_parse((uint8_t *)buf, size, &pkg) < 0 || pkg.data_len != (int)sizeof(cur)
            || ((const dcs_data_t *)pkg.data)->magic != DCS_MAGIC)
    {
        printf("[vmu] fichero danado o de otra version: se ignora\n");
        free(buf);
        return;
    }
    memcpy(&cur, pkg.data, sizeof(cur));
    memcpy(&written, &cur, sizeof(cur));
    have_written = 1;
    free(buf);
    printf("[vmu] cargado: opciones %d, puntuaciones %d, desbloqueos %d\n", cur.has_set, cur.has_score, cur.has_done);
}

static void flush(void)
{
    maple_device_t *dev;
    vmu_pkg_t pkg;
    uint8_t *out = NULL, icon[512];
    int out_size = 0, x, y, r;

    if(have_written && memcmp(&cur, &written, sizeof(cur)) == 0) return;   /* nada nuevo */
    if(!(dev = find_vmu())) return;

    memset(&pkg, 0, sizeof(pkg));
    strcpy(pkg.desc_short, "GHOSTS'N DEMONS");
    strcpy(pkg.desc_long, "Ghosts'n Demons: options, scores");
    strcpy(pkg.app_id, "GNDEMONS");
    pkg.icon_cnt = 1;
    pkg.icon_anim_speed = 0;
    pkg.eyecatch_type = VMUPKG_EC_NONE;
    pkg.icon_pal[0] = 0xF113;   /* fondo azul oscuro */
    pkg.icon_pal[1] = 0xF000;   /* borde negro */
    pkg.icon_pal[2] = 0xFCCC;   /* filo plateado */
    pkg.icon_pal[3] = 0xFC11;   /* rojo */
    pkg.icon_pal[4] = 0xFFFF;   /* cruz blanca */
    for(y = 0; y < 32; y++)
    {
        for(x = 0; x < 32; x += 2)
        {
            int a = icon_rows[y][x] == '.' ? 0 : icon_rows[y][x] - '0';
            int b = icon_rows[y][x + 1] == '.' ? 0 : icon_rows[y][x + 1] - '0';
            icon[y * 16 + x / 2] = (uint8_t)((a << 4) | b);
        }
    }
    pkg.icon_data = icon;
    pkg.data = (const uint8_t *)&cur;
    pkg.data_len = sizeof(cur);
    if(vmu_pkg_build(&pkg, &out, &out_size) < 0 || !out)
    {
        printf("[vmu] no se pudo preparar el fichero\n");
        return;
    }
    r = vmufs_write(dev, DCS_FILE, out, out_size, VMUFS_OVERWRITE);
    free(out);
    if(r < 0)
    {
        printf("[vmu] no se pudo escribir (tarjeta llena o retirada)\n");
        return;
    }
    memcpy(&written, &cur, sizeof(cur));
    have_written = 1;
    printf("[vmu] guardado (%d bytes)\n", out_size);
}

int dcsave_get_settings(void *dst, unsigned size)
{
    load_once();
    if(!cur.has_set || cur.set_size != size || size > DCS_BLOB) return 0;
    memcpy(dst, cur.blob, size);
    return 1;
}

void dcsave_put_settings(const void *src, unsigned size)
{
    load_once();
    if(size > DCS_BLOB) return;
    if(cur.has_score && cur.set_size != size) cur.has_score = 0;  /* las puntuaciones van detras: se recolocan */
    if(cur.has_score) memmove(cur.blob + size, cur.blob + cur.set_size, cur.score_size);
    memcpy(cur.blob, src, size);
    cur.set_size = size;
    cur.has_set = 1;
    cur.keyver = DCS_KEYVER;
    flush();
}

int dcsave_get_scores(void *dst, unsigned size)
{
    load_once();
    if(!cur.has_score || cur.score_size != size || cur.set_size + size > DCS_BLOB) return 0;
    memcpy(dst, cur.blob + cur.set_size, size);
    return 1;
}

void dcsave_put_scores(const void *src, unsigned size, unsigned set_size)
{
    load_once();
    if(!cur.has_set) cur.set_size = set_size;       /* reserva el hueco de las opciones aunque no esten aun */
    if(cur.set_size + size > DCS_BLOB) return;
    memcpy(cur.blob + cur.set_size, src, size);
    cur.score_size = size;
    cur.has_score = 1;
    flush();
}

unsigned dcsave_get_done(int set)
{
    load_once();
    if(!cur.has_done || set < 0 || set >= DCS_MAX_SETS) return 0;
    return cur.done[set];
}

void dcsave_put_done(int set, unsigned times)
{
    load_once();
    if(set < 0 || set >= DCS_MAX_SETS) return;
    cur.done[set] = times;
    cur.has_done = 1;
}

void dcsave_flush(void)
{
    load_once();
    flush();
}

int dcsave_keys_current(void)
{
    load_once();
    return cur.keyver == DCS_KEYVER;
}
