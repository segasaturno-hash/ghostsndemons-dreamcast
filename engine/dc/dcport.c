/*
 * OpenBOR - http://www.LavaLit.com
 * -----------------------------------------------------------------------
 * Licensed under the BSD license, see LICENSE in OpenBOR root for details.
 *
 * Copyright (c) 2004 - 2011 OpenBOR Team
 */

/////////////////////////////////////////////////////////////////////////////

#include "dcport.h"
#include "timer.h"
#include "openbor.h"
#include "packfile.h"

/////////////////////////////////////////////////////////////////////////////

/* KOS 2.x: el pak se abre con el fs de KOS */
char packfile[128] = {"/cd/BOR.PAK"};
int cd_lba;

/////////////////////////////////////////////////////////////////////////////

unsigned readmsb32(const unsigned char *src)
{
	return
		((((unsigned)(src[0])) & 0xFF) << 24) |
		((((unsigned)(src[1])) & 0xFF) << 16) |
		((((unsigned)(src[2])) & 0xFF) <<  8) |
		((((unsigned)(src[3])) & 0xFF) <<  0);
}

/////////////////////////////////////////////////////////////////////////////

void borExit(int reset)
{
	/* no reiniciar: dejar la consola serie a la vista para leer el log */
	printf("\n[DC] motor detenido (no se reinicia)\n");
	for(;;) thd_sleep(1000);
}

/////////////////////////////////////////////////////////////////////////////

int main(int argc, char** argv)
{
	setSystemRam();
	getRamStatus(BYTES);
	packfile_mode(1);   /* KOS 2.x: con cache (tabla del pak en RAM, datos en VRAM) */
    /* KOS 2.x: sin la BIOS del GD-ROM; el pak se lee con el fs de KOS (/cd) */
    cd_lba = 0;
	openborMain(argc, argv);
	return 0;
}

/////////////////////////////////////////////////////////////////////////////


/* diagnostico de memoria: avisa de los malloc/calloc que fallan (con su tamano y quien llama no se sabe, pero el tamano
   suele bastar) */
extern void *__real_malloc(size_t n);
extern void *__real_calloc(size_t a, size_t b);
void *__wrap_malloc(size_t n)
{
    void *p = __real_malloc(n);
    if(!p && n) printf("[memoria] malloc(%u) FALLA desde %p\n", (unsigned)n, __builtin_return_address(0));
    return p;
}
void *__wrap_calloc(size_t a, size_t b)
{
    void *p = __real_calloc(a, b);
    if(!p && a && b) printf("[memoria] calloc(%u x %u) FALLA\n", (unsigned)a, (unsigned)b);
    return p;
}


/* diagnostico de salidas: cuando el motor o KOS salen a la BIOS (exit, abort, assert, excepcion) el emulador se cierra y
   el ultimo mensaje no llega a leerse. Aqui se dice quien pide la salida y se esperan 10 s antes de dejarla seguir. */
extern void timer_spin_sleep(int ms);
extern void __real_arch_exit(void);
extern void __real_arch_abort(void);
extern void __real_arch_menu(void);
extern void __real_abort(void);
extern void __real_exit(int c);
static int dc_exit_seen = 0;
int dc_exit_wait = 0;       /* solo en discos de pruebas (data/dcdebug.txt): en el juego normal se sale sin esperar */
static void dc_exit_note(const char *who, void *ra)
{
    if(dc_exit_seen) return;
    dc_exit_seen = 1;
    printf("\n[salida] %s pedido desde %p (resolver con sh-elf-addr2line)\n", who, ra);
    if(dc_exit_wait) timer_spin_sleep(10000);
}
void __wrap_arch_exit(void)  { dc_exit_note("arch_exit", __builtin_return_address(0)); __real_arch_exit(); }
void __wrap_arch_abort(void) { dc_exit_note("arch_abort", __builtin_return_address(0)); __real_arch_abort(); }
void __wrap_arch_menu(void)  { dc_exit_note("arch_menu", __builtin_return_address(0)); __real_arch_menu(); }
void __wrap_abort(void)      { dc_exit_note("abort", __builtin_return_address(0)); __real_abort(); for(;;); }
void __wrap_exit(int c)      { dc_exit_note("exit", __builtin_return_address(0)); __real_exit(c); for(;;); }

/* vigilante de cuelgues: si el bucle del juego no avanza en 3 s, imprime donde esta parado el hilo principal
   (pc, pr, estado y direcciones de codigo de la pila) para resolverlo con sh-elf-addr2line */
#include <kos/thread.h>
volatile unsigned dc_hb = 0;
static kthread_t *wd_main = NULL;
static void *wd_thread(void *arg)
{
    unsigned last = dc_hb;
    int stuck = 0;
    (void)arg;
    for(;;)
    {
        thd_sleep(1000);
        if(dc_hb != last) { last = dc_hb; stuck = 0; continue; }
        if(++stuck == 3 && wd_main)
        {
            unsigned *sp = (unsigned *)wd_main->context.r[15];
            int i, n = 0;
            printf("[cuelgue] el juego no avanza: pc=%08x pr=%08x sp=%08x estado=%d wait_msg=%s\n", (unsigned)wd_main->context.pc,
                   (unsigned)wd_main->context.pr, (unsigned)sp, (int)wd_main->state, wd_main->wait_msg ? wd_main->wait_msg : "-");
            for(i = 0; i < 400 && n < 40 && (unsigned)(sp + i) < 0x8d000000u; i++)
                if(sp[i] >= 0x8c010000u && sp[i] < 0x8c900000u && !(sp[i] & 1)) { printf("[cuelgue]   pila+%d: %08x\n", i * 4, sp[i]); n++; }
        }
    }
    return NULL;
}
void dc_watchdog_start(void)
{
    wd_main = thd_get_current();
    thd_create(1, wd_thread, NULL);
}
