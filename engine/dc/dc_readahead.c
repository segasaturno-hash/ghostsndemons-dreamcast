/*
 * OpenBOR Dreamcast (KOS 2.x): lectura anticipada de los ficheros del disco (/cd).
 * Adaptado del port BennuGD2 para Dreamcast (compat/dc_readahead.c).
 *
 * fs_iso9660 de KallistiOS solo pide al GD-ROM varios sectores de una vez si el
 * bufer de destino esta alineado a 32 bytes y se lee desde el principio de un
 * sector; si no, lee sector a sector (2 KB por orden). OpenBOR lee el pak con
 * bufferes propios sin esa alineacion (packfile_mode(0)), asi que todo iba sector
 * a sector. Aqui, para cada fichero de /cd abierto en lectura, las lecturas pequenas
 * o desalineadas se sirven de un bufer alineado que se llena de 32 KB en 32 KB con
 * una sola orden; las grandes y alineadas pasan directas.
 *
 * Enlazar con -Wl,--wrap=fs_open,--wrap=fs_read,--wrap=fs_seek,--wrap=fs_tell,--wrap=fs_close
 */
#include <kos.h>
#include <malloc.h>
#include <string.h>
#include <stdio.h>

#define RA_SLOTS  12
#define RA_SIZE   (32 * 1024)

typedef struct {
    file_t    fd;          /* FILEHND_INVALID = libre */
    off_t     pos, size;   /* posicion logica y tamano del fichero */
    off_t     bpos;        /* posicion del bufer en el fichero */
    int       blen;        /* bytes validos en el bufer */
    uint8_t  *buf;
} ra_t;

static ra_t ra[RA_SLOTS];
static int ra_ready = 0;
static mutex_t ra_mtx = MUTEX_INITIALIZER;

file_t  __real_fs_open(const char *fn, int mode);
ssize_t __real_fs_read(file_t fd, void *buf, size_t n);
off_t   __real_fs_seek(file_t fd, off_t off, int whence);
off_t   __real_fs_tell(file_t fd);
int     __real_fs_close(file_t fd);

static ra_t *find(file_t fd)
{
    int i;
    if(!ra_ready || fd == FILEHND_INVALID) return NULL;
    for(i = 0; i < RA_SLOTS; i++) if(ra[i].fd == fd) return &ra[i];
    return NULL;
}

static void ra_register(file_t fd)
{
    int i;
    mutex_lock(&ra_mtx);
    if(!ra_ready) { for(i = 0; i < RA_SLOTS; i++) ra[i].fd = FILEHND_INVALID; ra_ready = 1; }
    for(i = 0; i < RA_SLOTS; i++)
        if(ra[i].fd == FILEHND_INVALID) {
            ra[i].fd = fd;
            ra[i].pos = 0;
            ra[i].size = (off_t)fs_total(fd);
            ra[i].bpos = 0;
            ra[i].blen = 0;
            ra[i].buf = NULL;
            break;
        }
    mutex_unlock(&ra_mtx);   /* sin hueco libre: ese fichero se lee como siempre */
}

static int is_cd_path(const char *fn)
{
    const char *wd;
    if(!fn) return 0;
    if(fn[0] == '/') return !strncmp(fn, "/cd/", 4);
    wd = fs_getwd();
    return wd && !strncmp(wd, "/cd", 3);
}

file_t __wrap_fs_open(const char *fn, int mode)
{
    file_t f = __real_fs_open(fn, mode);
    if(f != FILEHND_INVALID && (mode & O_MODE_MASK) == O_RDONLY && !(mode & O_DIR) && is_cd_path(fn))
        ra_register(f);
    return f;
}

ssize_t __wrap_fs_read(file_t fd, void *dst, size_t n)
{
    ra_t *r = find(fd);
    uint8_t *out = dst;
    size_t done = 0;
    if(!r) return __real_fs_read(fd, dst, n);
    if(r->pos >= r->size) return 0;
    if((off_t)n > r->size - r->pos) n = (size_t)(r->size - r->pos);
    while(done < n) {
        size_t left;
        ssize_t got;
        /* lo que ya esta en el bufer */
        if(r->blen && r->pos >= r->bpos && r->pos < r->bpos + r->blen) {
            size_t k = (size_t)(r->bpos + r->blen - r->pos);
            if(k > n - done) k = n - done;
            memcpy(out + done, r->buf + (r->pos - r->bpos), k);
            r->pos += k; done += k;
            continue;
        }
        left = n - done;
        /* grande, desde principio de sector y a destino alineado: directo */
        if(!(r->pos & 2047) && left >= 2048 && !((uintptr_t)(out + done) & 31)) {
            size_t k = left & ~(size_t)2047;
            if(__real_fs_seek(fd, r->pos, SEEK_SET) < 0) break;
            got = __real_fs_read(fd, out + done, k);
            if(got <= 0) break;
            r->pos += got; done += got;
            continue;
        }
        /* si no, se llena el bufer (alineado, desde principio de sector) */
        if(!r->buf && !(r->buf = memalign(32, RA_SIZE))) {
            if(__real_fs_seek(fd, r->pos, SEEK_SET) < 0) break;   /* sin RAM: como siempre */
            got = __real_fs_read(fd, out + done, left);
            if(got > 0) { r->pos += got; done += got; }
            break;
        }
        r->bpos = r->pos & ~(off_t)2047;
        r->blen = 0;
        if(__real_fs_seek(fd, r->bpos, SEEK_SET) < 0) break;
        got = __real_fs_read(fd, r->buf, RA_SIZE);
        if(got <= 0 || r->bpos + got <= r->pos) break;
        r->blen = (int)got;
    }
    return (ssize_t)done;
}

off_t __wrap_fs_seek(file_t fd, off_t off, int whence)
{
    ra_t *r = find(fd);
    off_t p;
    if(!r) return __real_fs_seek(fd, off, whence);
    p = whence == SEEK_SET ? off : whence == SEEK_CUR ? r->pos + off : r->size + off;
    if(p < 0) p = 0;
    if(p > r->size) p = r->size;
    r->pos = p;
    return p;
}

off_t __wrap_fs_tell(file_t fd)
{
    ra_t *r = find(fd);
    return r ? r->pos : __real_fs_tell(fd);
}

int __wrap_fs_close(file_t fd)
{
    ra_t *r = find(fd);
    if(r) {
        mutex_lock(&ra_mtx);
        free(r->buf);
        r->buf = NULL;
        r->blen = 0;
        r->fd = FILEHND_INVALID;
        mutex_unlock(&ra_mtx);
    }
    return __real_fs_close(fd);
}
