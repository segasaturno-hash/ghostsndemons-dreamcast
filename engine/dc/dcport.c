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
        if((++stuck % 15) == 3 && wd_main)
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
/* perfilador por muestreo (solo con data/dcsamp.txt): el temporizador TMU1 interrumpe ~1000 veces por segundo y anota
   en que direccion estaba el hilo del juego. No toca el codigo medido (los contadores de dcprof leen el reloj dos veces
   por entidad y fase, y con 130 entidades eso doblaba la logica). El volcado sale con el de cuadros cada 30 s; se
   resuelve por funciones con dcwork/samp.py. */
#include <arch/irq.h>
#include <arch/timer.h>
#define SAMP_HASH 8192
static unsigned *samp_pc = NULL;
static unsigned short *samp_n = NULL;
static unsigned *samp_rpc = NULL;
static unsigned short *samp_rn = NULL;
static volatile unsigned samp_total = 0, samp_other = 0, samp_lost = 0;
static volatile int samp_on = 0;
static void samp_irq(irq_t code, irq_context_t *ctx, void *data)
{
    unsigned pc, h;
    int k;
    (void)code; (void)data;
    timer_clear(TMU1);
    if(!samp_on) return;
    samp_total++;
    if(thd_get_current() != wd_main) { samp_other++; return; }      /* hilo de sonido o reposo (el juego espera al video) */
    /* tambien la direccion de retorno (PR): en las funciones hoja (strlen, malloc...) dice quien las llama */
    pc = (unsigned)ctx->pr & ~15u;
    h = ((pc >> 4) * 2654435761u) >> 19;
    for(k = 0; k < 24; k++, h = (h + 1) & (SAMP_HASH - 1))
    {
        if(samp_rpc[h] == pc) { if(samp_rn[h] < 65535) samp_rn[h]++; break; }
        if(!samp_rpc[h]) { samp_rpc[h] = pc; samp_rn[h] = 1; break; }
    }
    pc = (unsigned)ctx->pc & ~15u;
    h = ((pc >> 4) * 2654435761u) >> 19;
    for(k = 0; k < 24; k++, h = (h + 1) & (SAMP_HASH - 1))
    {
        if(samp_pc[h] == pc) { if(samp_n[h] < 65535) samp_n[h]++; return; }
        if(!samp_pc[h]) { samp_pc[h] = pc; samp_n[h] = 1; return; }
    }
    samp_lost++;
}
void dc_samp_start(void)
{
    samp_pc = calloc(SAMP_HASH, sizeof(unsigned));
    samp_n = calloc(SAMP_HASH, sizeof(unsigned short));
    samp_rpc = calloc(SAMP_HASH, sizeof(unsigned));
    samp_rn = calloc(SAMP_HASH, sizeof(unsigned short));
    if(!samp_pc || !samp_n || !samp_rpc || !samp_rn) { samp_pc = NULL; return; }
    irq_set_handler(EXC_TMU1_TUNI1, samp_irq, NULL);
    timer_prime(TMU1, 997, 1);
    timer_start(TMU1);
    samp_on = 1;
    printf("[muestreo] activo: 997 muestras por segundo\n");
}
void dc_samp_dump(void)
{
    int i, col = 0;
    if(!samp_pc || !samp_n) return;
    samp_on = 0;
    printf("[muestreo] total %u, fuera del hilo del juego (reposo o sonido) %u, sin sitio %u\n", samp_total, samp_other, samp_lost);
    for(i = 0; i < SAMP_HASH; i++)
        if(samp_pc[i] && samp_n[i] >= 3)
        {
            if(!col) printf("[m]");
            printf(" %x:%u", samp_pc[i], (unsigned)samp_n[i]);
            if(++col == 10) { printf("\n"); col = 0; }
        }
    if(col) printf("\n");
    for(i = 0, col = 0; i < SAMP_HASH; i++)
        if(samp_rpc[i] && samp_rn[i] >= 3)
        {
            if(!col) printf("[r]");
            printf(" %x:%u", samp_rpc[i], (unsigned)samp_rn[i]);
            if(++col == 10) { printf("\n"); col = 0; }
        }
    if(col) printf("\n");
    memset(samp_rpc, 0, SAMP_HASH * sizeof(unsigned));
    memset(samp_rn, 0, SAMP_HASH * sizeof(unsigned short));
    printf("[muestreo] fin\n");
    memset(samp_pc, 0, SAMP_HASH * sizeof(unsigned));
    memset(samp_n, 0, SAMP_HASH * sizeof(unsigned short));
    samp_total = samp_other = samp_lost = 0;
    samp_on = 1;
}

void dc_watchdog_start(void)
{
    wd_main = thd_get_current();
    thd_create(1, wd_thread, NULL);
}
