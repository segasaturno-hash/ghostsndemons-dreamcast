/*
 * OpenBOR - http://www.chronocrash.com
 * -----------------------------------------------------------------------
 * All rights reserved, see LICENSE in OpenBOR root for details.
 *
 * Copyright (c) 2004 - 2014 OpenBOR Team
 */

/*
**	Sound mixer.
**	High quality, with support for ADPCM and Vorbis-compressed music.
**
**	Also plays WAV files (both 8-bit and 16-bit).
**	Note: 8-bit wavs are unsigned, 16-bit wavs are signed!!!
**
**
**	Function naming convention:
**	- Public functions start with "sound_"
**	- Music-related functions end with "_music"
**	- Soundeffect-related functions end with "_sample"
**
**
**	To do:
**	- I think it's stable now, but stay alert!
**	- test 16-bit soundfx
**
**
**	Note:
**  If any of the #defines are increased in size
**  pay close attention to the the size of variables
**  which are used in conjunction with it.  You could
**  be going beyond the variable's current size which
**  will cause errors!!!
*/

#include <stdio.h>
#include <string.h>
/*
Caution: move vorbis headers here otherwise the structs will
 get poisoned by #pragma in other header files, i.e. list.h
*/
#ifdef DC
#include <vorbis/ivorbisfile.h>
#elif TREMOR
#include <tremor/ivorbisfile.h>
#else
#include <vorbis/vorbisfile.h>
#endif
#include "openbor.h"
#include "adpcm.h"
#include "borendian.h"
#ifdef DC
/* compat-aica: los efectos van a la RAM de sonido y los reproduce la AICA por hardware
   (la CPU solo mezcla la musica). Si la RAM de sonido se llena, el efecto se queda en RAM y se mezcla. */
#include <dc/sound/sfxmgr.h>
#include <dc/sound/sound.h>
extern unsigned long long timer_ms_gettime64(void);
static char compat_aica_dummy;
long compat_aica_bytes = 0;
int compat_aica_count = 0;
/* los primeros efectos se cargan antes de que arranque el stream de musica: el driver de la AICA
   (snd_init, idempotente) tiene que estar listo antes de reservar RAM de sonido */
static void compat_aica_ready(void)
{
    static int done = 0;
    if(!done) { snd_init(); done = 1; }
}

/* compat-aica: efectos LARGOS (mas de 65534 muestras, limite de snd_sfx) en ADPCM de 4 bits: los datos se
   quedan en RAM principal (la mitad que en 8 bits) y se reproducen por streams ADPCM de KOS, que decodifica
   la AICA. El hilo de sonido (dc/sblaster.c) arranca, para y alimenta los streams (compat_aica_poll); el hilo
   del juego solo deja ordenes. */
#include <dc/sound/stream.h>
#include <kos/thread.h>
/* KOS admite 4 streams; la musica usa 1: los 3 restantes son para efectos largos. Ningun sonido del juego se
   pide en bucle (las 98 llamadas a playsample de los scripts pasan bucle = 0: tools/loopfx.py), asi que
   aqui no se hace bucle: una peticion de bucle suena una vez (contado en compat_lfx_noloop). */
#define LFX_MAX 3
#define LFX_BUF 16384
typedef struct
{
    volatile int cmd;           /* 0 nada, 1 arrancar, 2 parar */
    volatile int state;         /* 0 libre, 1 sonando, 2 datos agotados (callando) */
    snd_stream_hnd_t h;
    const unsigned char *data;
    int bytes, pos, loop, freq, vol, pan, tail;
    unsigned long long started; /* para elegir el mas antiguo al sustituir */
    int owner;                  /* canal del motor (vchannel) que lo usa */
} lfx_t;
static lfx_t lfx[LFX_MAX] = { { 0, 0, -1 }, { 0, 0, -1 }, { 0, 0, -1 } };
static unsigned char lfx_buf[LFX_MAX][LFX_BUF] __attribute__((aligned(32)));
int compat_lfx_plays = 0, compat_lfx_busy = 0, compat_lfx_replaced = 0, compat_lfx_noloop = 0;

static void *lfx_cb(snd_stream_hnd_t hnd, int need, int *got)
{
    int i, n;
    lfx_t *L = NULL;
    for(i = 0; i < LFX_MAX; i++) if(lfx[i].h == hnd) { L = &lfx[i]; break; }
    *got = 0;
    if(!L || L->state != 1) return NULL;
    if(L->pos >= L->bytes)
    {
        if(L->loop) L->pos = 0;
        else { L->state = 2; return NULL; }
    }
    if(need > LFX_BUF) need = LFX_BUF;
    n = L->bytes - L->pos;
    if(n > need) n = need;
    memcpy(lfx_buf[i], L->data + L->pos, n);
    /* se entrega SIEMPRE lo pedido: un trozo final mas corto deja la escritura en la RAM de sonido en una
       posicion no alineada y el DMA G2 falla ("Unaligned g2bus DMA"). El relleno es silencio ADPCM
       (0x80: un nibble sube y el otro baja lo mismo) */
    if(n < need) memset(lfx_buf[i] + n, 0x80, need - n);
    L->pos += n;
    *got = need;
    return lfx_buf[i];
}

/* hilo de sonido: cada ~10 ms */
void compat_aica_poll(void)
{
    int i;
    for(i = 0; i < LFX_MAX; i++)
    {
        lfx_t *L = &lfx[i];
        if(L->cmd == 1)
        {
            if(L->h < 0) L->h = snd_stream_alloc(lfx_cb, LFX_BUF);
            if(L->h >= 0)
            {
                L->pos = 0;
                L->tail = 0;
                L->state = 1;
                snd_stream_start_adpcm(L->h, L->freq, 0);
                snd_stream_volume(L->h, L->vol);
                snd_stream_pan(L->h, L->pan, L->pan);
            }
            L->cmd = 0;
        }
        else if(L->cmd == 2)
        {
            if(L->h >= 0 && L->state) snd_stream_stop(L->h);
            L->state = 0;
            L->cmd = 0;
        }
        if(L->state == 1) snd_stream_poll(L->h);
        else if(L->state == 2)
        {
            /* lo ya subido al bufer de la AICA aun suena: se para cuando ha dado tiempo a vaciarse */
            snd_stream_poll(L->h);
            if(++L->tail > 30) { snd_stream_stop(L->h); L->state = 0; }
        }
    }
}

/* ordena parar un stream y espera SIEMPRE a que el hilo de sonido lo confirme (antes de soltar sus datos o
   reutilizarlo). Solo hay estado != 0 si el hilo ya lo arranco, asi que el hilo existe y respondera. */
static void lfx_stop_wait(int i)
{
    if(i < 0 || i >= LFX_MAX) return;
    if(lfx[i].cmd == 1 && !lfx[i].state) { lfx[i].cmd = 0; return; }    /* aun no arrancado: se anula */
    if(!lfx[i].state) return;
    lfx[i].cmd = 2;
    while(lfx[i].cmd || lfx[i].state) thd_sleep(2);
}
#endif


#if LINUX || GP2X || OPENDINGUX || SYMBIAN
#define stricmp strcasecmp
#endif

#define		AUDIOCIDE_VERSION	"2.00"
#define		MIXSHIFT		     3	    // 2 should be OK
#define		MAXVOLUME		     64	    // 64 for backw. compat.
//#define		MAX_SAMPLES		     1024	// Should be well enough
#define		MAX_CHANNELS	     64	    // Should be well enough

// Hardware settings for SoundBlaster (change only if latency is too big)
#define		SB_BUFFER_SIZE		 0x8000
#define		SB_BUFFER_SIZE_MASK	 0x7FFF
#define		SB_WBUFFER_SIZE		 0x4000
#define		SB_WBUFFER_SIZE_MASK 0x3FFF
#define		MIXBUF_SIZE		     SB_BUFFER_SIZE*8
#define		PREMIX_SIZE		     1024
#define		MIX_BLOCK_SIZE		 32

// 20:12 fixed-point conversion macros.
// The maximum size of a sound is linked directly
// to the range of the fixed-point variables!
#define		INT_TO_FIX(i)		((unsigned int)i<<12)
#define		FIX_TO_INT(f)		((unsigned int)f>>12)
#define		MAX_SOUND_LEN		0xFFFFF
#define		CHANNEL_PLAYING		1
#define		CHANNEL_LOOPING		2
#ifdef DC
/* compat: rellenos mas pequenos y mas a menudo: descodificar 16K muestras de golpe costaba 3,3 ms y
   hacia perder un vsync cada ~11 cuadros (medido). 8 x 8K = 64K muestras: el mismo margen que antes
   (con 8 x 4K la musica podia quedarse sin datos en un paron y petardear). */
#define		MUSIC_NUM_BUFFERS	8
#define		MUSIC_BUF_SIZE		(8*1024)	// In samples
#else
#define		MUSIC_NUM_BUFFERS	4
#define		MUSIC_BUF_SIZE		(16*1024)	// In samples
#endif
#define		SOUND_MONO			1
#define		SOUND_STEREO		2

#ifndef DC
#pragma pack(4)
#endif

typedef struct
{
    int            active;		 // 1 = play, 2 = loop
    int				paused;
    int            samplenum;	 // Index of sound playing
    unsigned int   priority;	 // Used for SFX
    int				playid;
    int            volume[2];	 // Stereo :)
    int            channels;
    unsigned int   fp_samplepos; // Position (fixed-point)
    unsigned int   fp_period;	 // Period (fixed-point)
#ifdef DC
    int            aica;         // 1 = lo esta tocando la AICA (canal aica_chn)
    int            aica_chn;
    unsigned long long aica_start, aica_end;   // ms; aica_end = 0 si es en bucle
    int            aica_freq;
#endif
} channelstruct;

typedef struct
{
    void 		   *sampleptr;
    int			   soundlen;	 // Length in samples
    int            bits;		 // 8/16 bit
    int            frequency;    // 11025 * 1,2,4
    int            channels;
#ifdef DC
    int            aica;         // 1 = en la RAM de sonido (sampleptr apunta a un marcador, sin datos)
    sfxhnd_t       aica_hnd;
#endif
} samplestruct;

typedef struct
{
    samplestruct  sample;
    int index;
    char *filename;
} s_soundcache;

typedef struct
{
    int            active;
    int            paused;
    short 		   *buf[MUSIC_NUM_BUFFERS];
    unsigned int   fp_playto[MUSIC_NUM_BUFFERS];
    unsigned int   fp_samplepos;  // Position (fixed-point)
    unsigned int   fp_period;	  // Period (fixed-point)
    int			   playing_buffer;
    int            volume[2];
    int            channels;
} musicchannelstruct;


static List samplelist;
static s_soundcache *soundcache = NULL;
static int sound_cached = 0;
int sample_play_id = 0;
static channelstruct vchannel[MAX_CHANNELS];
static musicchannelstruct musicchannel;
static s32 *mixbuf = NULL;
static int playbits;
static int playfrequency;
static int max_channels = 0;

#ifdef XBOX
static char *DMAbuf8 = NULL;
static u16 *DMAbuf16 = NULL;
#endif

// Global shifter for hardware frequency adjustment (applied to periods)
static u32 hard_shift;

// Indicates whether the hardware is playing, and if mixing is active
static int mixing_active = 0;

// Indicates whether the sound system is initialized
static int mixing_inited = 0;

// Counts the total number of samples played
static u32 samplesplayed;

// Records type of currently playing music: 0=ADPCM, 1=Vorbis
static int music_type = 0;

//////////////////////////////// WAVE LOADER //////////////////////////////////

#ifndef DC
#ifdef SDL
#pragma pack(push, r1, 16)
#else
#pragma pack(push)
#endif
#pragma pack(1)
#endif


#define		HEX_RIFF	0x46464952
#define		HEX_WAVE	0x45564157
#define		HEX_fmt		0x20746D66
#define		HEX_data	0x61746164
#define		FMT_PCM		0x0001

static int loadwave(char *filename, char *packname, samplestruct *buf, unsigned int maxsize)
{
    struct
    {
        u32				riff;
        u32				size;
        u32				type;
    } riffheader;
    struct
    {
        u32				tag;
        u32				size;
    } rifftag;
    struct
    {
        u16				format;		// 1 = PCM
        u16				channels;	// Mono, stereo
        u32				samplerate;	// 11025, 22050, 44100
        u32				bps;		// Bytes/second
        u16				unknown;
        u16				samplebits;	// 8, 12, 16
    } fmt;

    int handle;
    int mulbytes;

    if(buf == NULL)
    {
        return 0;
    }

    if((handle = openpackfile(filename, packname)) == -1)
    {
        return 0;
    }
    if(readpackfile(handle, &riffheader, sizeof(riffheader)) != sizeof(riffheader))
    {
        closepackfile(handle);
        return 0;
    }

    riffheader.riff = SwapLSB32(riffheader.riff);
    riffheader.size = SwapLSB32(riffheader.size);
    riffheader.type = SwapLSB32(riffheader.type);

    if(riffheader.riff != HEX_RIFF || riffheader.type != HEX_WAVE)
    {
        closepackfile(handle);
        return 0;
    }

    rifftag.tag = 0;
    // Search for format tag
    while(rifftag.tag != HEX_fmt)
    {
        if(readpackfile(handle, &rifftag, sizeof(rifftag)) != sizeof(rifftag))
        {
            closepackfile(handle);
            return 0;
        }
        rifftag.tag = SwapLSB32(rifftag.tag);
        rifftag.size = SwapLSB32(rifftag.size);
        if(rifftag.tag != HEX_fmt)
        {
            seekpackfile(handle, rifftag.size, SEEK_CUR);
        }
    }
    if(readpackfile(handle, &fmt, sizeof(fmt)) != sizeof(fmt))
    {
        closepackfile(handle);
        return 0;
    }

    fmt.format = SwapLSB16(fmt.format);
    fmt.channels = SwapLSB16(fmt.channels);
    fmt.unknown = SwapLSB16(fmt.unknown);
    fmt.samplebits = SwapLSB16(fmt.samplebits);
    fmt.samplerate = SwapLSB32(fmt.samplerate);
    fmt.bps = SwapLSB32(fmt.bps);

    if(rifftag.size > sizeof(fmt))
    {
        seekpackfile(handle, rifftag.size - sizeof(fmt), SEEK_CUR);
    }

#ifdef DC
    /* compat-aica: efectos ya convertidos en PC a ADPCM Yamaha de 4 bits (tools/adpcmconv.py), canales
       separados (izquierdo entero y luego derecho): solo los puede tocar la AICA */
    if((fmt.format == 0x14 || fmt.format == 0x20) && fmt.samplebits == 4 && (fmt.channels == 1 || fmt.channels == 2))
    {
        int dsz;
        unsigned char *tmp;
        sfxhnd_t h = 0;
        while(rifftag.tag != HEX_data)
        {
            if(readpackfile(handle, &rifftag, sizeof(rifftag)) != sizeof(rifftag)) { closepackfile(handle); return 0; }
            rifftag.tag = SwapLSB32(rifftag.tag);
            rifftag.size = SwapLSB32(rifftag.size);
            if(rifftag.tag != HEX_data) seekpackfile(handle, rifftag.size, SEEK_CUR);
        }
        dsz = rifftag.size;
        compat_aica_ready();
        tmp = malloc(dsz + 32);
        if(tmp && readpackfile(handle, tmp, dsz) == dsz)
        {
            if(fmt.channels == 1 && dsz * 2 > 65534)
            {
                /* largo: se queda en RAM (ADPCM) y suena por stream */
                closepackfile(handle);
                buf->sampleptr = tmp;
                buf->aica = 2;
                buf->bits = 4;
                buf->channels = 1;
                buf->frequency = fmt.samplerate;
                buf->soundlen = dsz * 2;
                {
                    extern long compat_sound_bytes;
                    compat_sound_bytes += dsz;
                }
                return dsz;
            }
            h = snd_sfx_load_raw_buf((char *)tmp, dsz, fmt.samplerate, 4, fmt.channels);
        }
        free(tmp);
        closepackfile(handle);
        if(!h)
        {
            printf("[aica] sin sitio para '%s' (ADPCM, %d bytes)\n", filename, dsz);
            return 0;
        }
        buf->sampleptr = &compat_aica_dummy;
        buf->aica = 1;
        buf->aica_hnd = h;
        buf->bits = 4;
        buf->channels = fmt.channels;
        buf->frequency = fmt.samplerate;
        buf->soundlen = dsz * 2 / fmt.channels;
        compat_aica_bytes += dsz;
        compat_aica_count++;
        return dsz;
    }
#endif
    if(fmt.format != FMT_PCM || (fmt.channels != 1 && fmt.channels != 2) || (fmt.samplebits != 8 && fmt.samplebits != 16))
    {
        closepackfile(handle);
        return 0;
    }
    mulbytes = (fmt.samplebits == 16 ? 2 : 1);


    // Search for data tag
    while(rifftag.tag != HEX_data)
    {
        if(readpackfile(handle, &rifftag, sizeof(rifftag)) != sizeof(rifftag))
        {
            closepackfile(handle);
            return 0;
        }
        rifftag.tag = SwapLSB32(rifftag.tag);
        rifftag.size = SwapLSB32(rifftag.size);
        if(rifftag.tag != HEX_data)
        {
            seekpackfile(handle, rifftag.size, SEEK_CUR);
        }
    }

    if(rifftag.size < maxsize)
    {
        maxsize = rifftag.size;
    }
    if((buf->sampleptr = malloc(maxsize + 8)) == NULL)
    {
        closepackfile(handle);
        return 0;
    }
    if(fmt.samplebits == 8)
    {
        memset(buf->sampleptr, 0x80, maxsize + 8);
    }
    else
    {
        memset(buf->sampleptr, 0x80, maxsize + 8);
    }

    if( readpackfile(handle, buf->sampleptr, maxsize) != (int)maxsize)
    {
        if(buf->sampleptr != NULL)
        {
            free(buf->sampleptr);
            buf->sampleptr = NULL;
        }
        closepackfile(handle);
        return 0;
    }

    closepackfile(handle);

    buf->soundlen = maxsize / mulbytes;
    buf->bits = fmt.samplebits;
    buf->frequency = fmt.samplerate;
    buf->channels = fmt.channels;
#ifdef DC
    buf->aica = 0;
    {
        /* a la RAM de sonido: la AICA quiere PCM de 8 bits CON signo (el WAV es sin signo) */
        sfxhnd_t h = 0;
        unsigned int k;
        unsigned int per_chan = maxsize / mulbytes / fmt.channels;
        if(per_chan <= 65534)       /* limite de la AICA por canal; lo mas largo se mezcla como siempre */
        {
            unsigned char *up = (unsigned char *)buf->sampleptr, *sep = NULL;
            if(fmt.samplebits == 8)
                for(k = 0; k < maxsize; k++) up[k] ^= 0x80;
            if(fmt.channels == 2 && (sep = malloc(maxsize)) != NULL)
            {
                /* KOS quiere los canales separados (izquierdo entero, luego derecho) */
                unsigned int n = per_chan, half = maxsize / 2;
                if(mulbytes == 1)
                    for(k = 0; k < n; k++) { sep[k] = up[2 * k]; sep[half + k] = up[2 * k + 1]; }
                else
                    for(k = 0; k < n; k++)
                    {
                        ((unsigned short *)sep)[k] = ((unsigned short *)up)[2 * k];
                        ((unsigned short *)(sep + half))[k] = ((unsigned short *)up)[2 * k + 1];
                    }
                up = sep;
            }
            compat_aica_ready();
            if(fmt.channels == 1 || sep)
                h = snd_sfx_load_raw_buf((char *)up, maxsize, fmt.samplerate, fmt.samplebits, fmt.channels);
            free(sep);
            if(!h && fmt.samplebits == 8)
                for(k = 0; k < maxsize; k++) ((unsigned char *)buf->sampleptr)[k] ^= 0x80;
        }
        if(h)
        {
            free(buf->sampleptr);
            buf->sampleptr = &compat_aica_dummy;
            buf->aica = 1;
            buf->aica_hnd = h;
            compat_aica_bytes += maxsize;
            compat_aica_count++;
        }
        else
        {
            extern long compat_sound_bytes;     /* no cabe (o es largo): se queda en RAM y se mezcla */
            compat_sound_bytes += maxsize + 8;
        }
    }
#endif

    return maxsize;
}

int sound_reload_sample(int index)
{
    if(!mixing_inited)
    {
        return 0;
    }
    if(index < 0 || index >= sound_cached)
    {
        return 0;
    }
    if(!soundcache[index].sample.sampleptr)
    {
        //printf("packfile: '%s'\n", packfile);
        return loadwave(soundcache[index].filename, packfile, &(soundcache[index].sample), MAX_SOUND_LEN);
    }
    else
    {
        return 1;
    }
}


// Load a sound or return index
#ifdef DC
extern unsigned long long compat_phase_us[8];
extern unsigned long long timer_us_gettime64(void);
static int sound_load_sample_real(char *filename, char *packfilename, int iLog);
int sound_load_sample(char *filename, char *packfilename, int iLog)
{
    unsigned long long t0 = timer_us_gettime64();
    unsigned long long g0 = compat_phase_us[6];
    int r = sound_load_sample_real(filename, packfilename, iLog);
    compat_phase_us[4] += (timer_us_gettime64() - t0) - (compat_phase_us[6] - g0);   /* sin la lectura del GD */
    return r;
}
#define COMPAT_REAL_4
#endif
#ifdef DC
static int sound_load_sample_real(char *filename, char *packfilename, int iLog)
#else
int sound_load_sample(char *filename, char *packfilename, int iLog)
#endif
{
    s_soundcache *cache;
    samplestruct sample;
    static char convcache[256];
    if(!mixing_inited)
    {
        return -1;
    }
    /////////////////////////////
    strcpy(convcache, filename);
    lc(convcache, strlen(convcache));
    if(List_FindByName(&samplelist, convcache))
    {
        cache = &soundcache[(size_t)List_Retrieve(&samplelist)];
        if(!cache->sample.sampleptr)
        {
#ifdef DC
            static int nre = 0;
            if(nre++ < 20) printf("[sonido] recarga del GD en juego: %s\n", convcache);
#endif
            if(!sound_reload_sample(cache->index) && iLog)
            {
                printf("sound_load_sample can't restore sampleptr from file '%s'!\n", filename);
            }
        }
        return cache->index;
    }

    memset(&sample, 0, sizeof(sample));
    if(!loadwave(filename, packfilename, &sample, MAX_SOUND_LEN))
    {
        if(iLog)
        {
            printf("sound_load_sample can't load sample from file '%s'!\n", filename);
        }
        return -1;
    }

    __realloc(soundcache, sound_cached);
    soundcache[sound_cached].sample = sample;

    List_GotoLast(&samplelist);
    List_InsertAfter(&samplelist, (void *)(size_t)sound_cached, convcache);
    soundcache[sound_cached].index = sound_cached;
    soundcache[sound_cached].filename = List_GetName(&samplelist);

    sound_cached++;
    return sound_cached - 1;

}

// Changed to conserve memory: added this function
void sound_unload_sample(int index)
{
    if(!mixing_inited)
    {
        return;
    }
    if(index < 0 || index >= sound_cached)
    {
        return;
    }
    if(soundcache[index].sample.sampleptr != NULL)
    {
#ifdef DC
        /* compat: un efecto corto vive en la RAM de sonido (no ocupa RAM principal). Si se descarga, el
           siguiente loadsample() de un script lo vuelve a leer del GD en mitad del juego (medido: 29 ms en
           key.c). Se queda cargado mientras sobre RAM de sonido. */
        if(soundcache[index].sample.aica == 1 && snd_mem_available() > 512 * 1024)
        {
            return;
        }
        if(soundcache[index].sample.aica)
        {
            int c;
            for(c = 0; c < max_channels; c++)       /* que no siga sonando lo que se descarga */
                if(vchannel[c].active && vchannel[c].aica && vchannel[c].samplenum == index)
                {
                    if(vchannel[c].aica == 2) lfx_stop_wait(vchannel[c].aica_chn);
                    else snd_sfx_stop(vchannel[c].aica_chn);
                    vchannel[c].active = 0;
                }
            if(soundcache[index].sample.aica == 2)
            {
                for(c = 0; c < LFX_MAX; c++)        /* por si un stream aun lee estos datos */
                    if(lfx[c].state && lfx[c].data == soundcache[index].sample.sampleptr) lfx_stop_wait(c);
                free(soundcache[index].sample.sampleptr);
            }
            else snd_sfx_unload(soundcache[index].sample.aica_hnd);
        }
        else
#endif
        free(soundcache[index].sample.sampleptr);
        soundcache[index].sample.sampleptr = NULL;
        memset(&soundcache[index].sample, 0, sizeof(samplestruct));
    }
}

void sound_unload_all_samples()
{
    int i;
    if(!soundcache)
    {
        return;
    }
    for(i = 0; i < sound_cached; i++)
    {
        sound_unload_sample(i);
    }
    List_Clear(&samplelist);
    free(soundcache);
    soundcache = NULL;
    sound_cached = 0;
}

#ifndef DC
#ifdef SDL
#pragma pack(pop, r1)
#else
#pragma pack(pop)
#endif
#endif

/////////////////////////////// Mix to DMA //////////////////////////////////
// Mixbuffer / DMA buffer data handling
// Writes mixbuffer data (16-bit mixed in 32-bit array)
// to 8-bit or 16-bit DMA buffer.

// Fill the mixbuffer with silence
static void clearmixbuffer(unsigned int *buf, int n)
{
    while((--n) >= 0)
    {
        *buf = 0x8000 << MIXSHIFT;
        ++buf;
    }
}

#ifdef XBOX
static int mixtoDMAlow(unsigned int *mbuf, char *dbuf, int dmaoffs, int numbytes)
{
    static int u;
    while((--numbytes) >= 0)
    {
        dmaoffs &= SB_BUFFER_SIZE_MASK;
        u = *mbuf >> (MIXSHIFT + 8);
        if(u < 0)
        {
            u = 0;
        }
        else if(u > 0xFF)
        {
            u = 0xFF;
        }
        dbuf[dmaoffs] = u;
        ++mbuf;
        ++dmaoffs;
    }
    dmaoffs &= SB_BUFFER_SIZE_MASK;
    return dmaoffs;
}



static int mixtoDMAhigh(unsigned int *mbuf, unsigned short *dbuf, int dmaoffs, int numwords)
{
    static unsigned int u;
    while((--numwords) >= 0)
    {
        dmaoffs &= SB_WBUFFER_SIZE_MASK;
        //u = *mbuf ;
        u = *mbuf >> MIXSHIFT;
        if(u < 0)
        {
            u = 0;
        }
        else if(u > 0xFFFF)
        {
            u = 0xFFFF;
        }
        dbuf[dmaoffs] = u;
        ++mbuf;
        ++dmaoffs;
    }
    dmaoffs &= SB_WBUFFER_SIZE_MASK;
    return dmaoffs;
}
#endif



/////////////////////////////////// Mixers ///////////////////////////////////
// Mixers: mix (16-bit) in the mixbuffer, then write to DMA memory (see above).
// The mixing code handles fixed-point conversion and looping.

#ifdef DC
/* compat-niveles. En PC todo pasa por este mezclador: cada fuente sale a 1/8 (MIXSHIFT 3), la musica con
   ganancia musicvol/64 (100/64 de fabrica) y los efectos con 64/64. En Dreamcast los efectos los reproduce
   la AICA y solo la musica pasa por aqui: con el efecto a volumen 255 y la musica a 1/8 los efectos sonaban
   18 dB mas fuertes respecto a la musica que en PC (medido en una captura: musica con picos de -18 dBFS,
   efectos a 0 dBFS y saturando al coincidir varios).
   Ahora: salida del mezclador x 41/128 (musica de fabrica = 0,50 de la escala) y efectos de la AICA a
   82/255 (0,32): la misma proporcion musica/efectos que en PC (1,56), todo 12 dB mas alto que el PC en
   crudo y con 6 dB de margen para que varios efectos a la vez no saturen. */
#define DC_MIX_NUM 41
#define DC_MIX_SH  7
#define DC_FX_VOL  82
#endif
static int dmamixpos;
int compat_nomusic = 0;

// Input: number of input samples to mix
static void mixaudio(unsigned int todo)
{

    static int i, chan, lvolume, rvolume, lmusic, rmusic;
    static unsigned int fp_pos, fp_period, fp_len, fp_playto;
    static int snum;
    static unsigned char *sptr8;
    static short *sptr16;

    // First mix the music, if playing
    if(musicchannel.active && !musicchannel.paused)
    {

        sptr16 = musicchannel.buf[musicchannel.playing_buffer];
        fp_playto = musicchannel.fp_playto[musicchannel.playing_buffer];
        fp_pos = musicchannel.fp_samplepos;
        fp_period = musicchannel.fp_period;
        lvolume = musicchannel.volume[0];
        rvolume = musicchannel.volume[1];
#ifdef DC
        if(compat_nomusic) lvolume = rvolume = 0;   /* SOLO pruebas: data/dcnomusic.txt */
#endif

        // Mix it
        for(i = 0; i < (int)todo;)
        {

            // Reached end of playable area,
            // switch buffers or stop
            if(fp_pos >= fp_playto)
            {
                // Done playing this one
                musicchannel.fp_playto[musicchannel.playing_buffer] = 0;
                // Advance to next buffer
                musicchannel.playing_buffer++;
                musicchannel.playing_buffer %= MUSIC_NUM_BUFFERS;
                // Correct position in next buffer
                fp_pos = fp_pos - fp_playto;
                // Anything to play?
                if(fp_pos < musicchannel.fp_playto[musicchannel.playing_buffer])
                {
                    // Yeah, switch!
                    sptr16 = musicchannel.buf[musicchannel.playing_buffer];
                    fp_playto = musicchannel.fp_playto[musicchannel.playing_buffer];
                }
                else
                {
                    // Nothing more to do
                    // Also disable this buffer, just incase
                    musicchannel.fp_playto[musicchannel.playing_buffer] = 0;
                    fp_pos = 0;
                    musicchannel.active = 0;
                    // End for
                    break;
                }
            }

            // Mix a sample
            lmusic = rmusic = sptr16[FIX_TO_INT(fp_pos)];
            lmusic = (lmusic * lvolume / MAXVOLUME);
            rmusic = (rmusic * rvolume / MAXVOLUME);
            mixbuf[i++] += lmusic;
            if(musicchannel.channels == SOUND_MONO)
            {
                mixbuf[i++] += rmusic;
            }
            fp_pos += fp_period;
        }
        musicchannel.fp_samplepos = fp_pos;
    }


    for(chan = 0; chan < max_channels; chan++)
    {
        if(vchannel[chan].active && !vchannel[chan].paused)
        {
            unsigned modlen;
#ifdef DC
            if(vchannel[chan].aica) continue;       /* lo toca la AICA */
#endif
            snum = vchannel[chan].samplenum;
            if(!soundcache[snum].sample.sampleptr)
            {
                vchannel[chan].active = 0;
                continue;
            }
            modlen = soundcache[snum].sample.soundlen;
            fp_len = INT_TO_FIX(soundcache[snum].sample.soundlen);
            fp_pos = vchannel[chan].fp_samplepos;
            fp_period = vchannel[chan].fp_period;
            lvolume = vchannel[chan].volume[0];
            rvolume = vchannel[chan].volume[1];
            if(fp_len < 1)
            {
                fp_len = 1;
            }
            if(modlen < 1)
            {
                modlen = 1;
            }
            if(soundcache[snum].sample.bits == 8)
            {
                sptr8 = soundcache[snum].sample.sampleptr;
                for(i = 0; i < (int)todo;)
                {
                    lmusic = rmusic = sptr8[FIX_TO_INT(fp_pos)];
                    mixbuf[i++] += ((lmusic << 8) * lvolume / MAXVOLUME) - 0x8000;
                    if(vchannel[chan].channels == SOUND_MONO)
                    {
                        mixbuf[i++] += ((rmusic << 8) * rvolume / MAXVOLUME) - 0x8000;
                    }
                    fp_pos += fp_period;

                    // Reached end of sample, stop or loop
                    if(fp_pos >= fp_len)
                    {
                        fp_pos %= fp_len; // = INT_TO_FIX(0);
                        if(vchannel[chan].active != CHANNEL_LOOPING)
                        {
                            vchannel[chan].active = 0;
                            break;
                        }
                    }
                }
            }
            else if(soundcache[snum].sample.bits == 16)
            {
                sptr16 = soundcache[snum].sample.sampleptr;
                for(i = 0; i < (int)todo;)
                {
                    lmusic = rmusic = sptr16[FIX_TO_INT(fp_pos)];
                    mixbuf[i++] += (lmusic * lvolume / MAXVOLUME);
                    if(vchannel[chan].channels == SOUND_MONO)
                    {
                        mixbuf[i++] += (rmusic * rvolume / MAXVOLUME);
                    }
                    fp_pos += fp_period;

                    // Reached end of sample, stop or loop
                    if(fp_pos >= fp_len)
                    {
                        fp_pos %= fp_len; // = INT_TO_FIX(0);
                        if(vchannel[chan].active != CHANNEL_LOOPING)
                        {
                            vchannel[chan].active = 0;
                            break;
                        }
                    }
                }
            }
            vchannel[chan].fp_samplepos = fp_pos;
        }
    }
}

//////////////////////////////// ISR ///////////////////////////////////
// Called by Soundblaster ISR

#ifdef XBOX

int get_mixingactive()
{
    return mixing_active ;
}

unsigned char *updatemixing_xbox(unsigned int todo)
{
    static int curdmapos;
    if (!mixing_active)
    {
        return NULL;
    }
    clearmixbuffer(mixbuf, todo);
    mixaudio(todo);
    samplesplayed += (todo >> 1);
    dmamixpos = mixtoDMAhigh(mixbuf, DMAbuf16, 0, todo);
    return (unsigned char *)DMAbuf16;
}

#else

void update_sample(unsigned char *buf, int size)
{
    int i, u, todo = size;
    if (playbits == 16)
    {
        todo >>= 1;
    }

    clearmixbuffer((unsigned int *)mixbuf, todo);
    mixaudio(todo);
    samplesplayed += (todo >> 1);

    if (playbits == 8)
    {
        unsigned char *dst = buf;
        for(i = 0; i < todo; i++)
        {
            u = mixbuf[i] >> (MIXSHIFT + 8);
            if (u < 0)
            {
                u = 0;
            }
            else if (u > 0xff)
            {
                u = 0xff;
            }
            dst[i] = u;
        }
    }
    else
    {
        unsigned short *dst = (unsigned short *)buf;
        for(i = 0; i < todo; i++)
        {
#ifdef DC
            /* compat-niveles: ver DC_MIX_NUM mas arriba */
            u = (((mixbuf[i] - (0x8000 << MIXSHIFT)) * DC_MIX_NUM) >> DC_MIX_SH) + 0x8000;
#else
            u = mixbuf[i] >> MIXSHIFT;
#endif
            if (u < 0)
            {
                u = 0;
            }
            else if (u > 0xffff)
            {
                u = 0xffff;
            }
            u ^= 0x8000;
            dst[i] = u;
        }
    }
}
#endif

////////////////////////// Sound effects control /////////////////////////////
// Functions to start, stop, loop, etc.

// Speed in percents of normal.
// Returns channel the sample is played on or -1 if not playing.
#ifdef DC
/* para lo que suena en un canal de la AICA (efecto corto o stream de un efecto largo) */
static void compat_chan_stop(int c)
{
    if(!vchannel[c].active || !vchannel[c].aica) return;
    if(vchannel[c].aica == 2)
    {
        int s = vchannel[c].aica_chn;
        if(s >= 0 && s < LFX_MAX && lfx[s].state) lfx[s].cmd = 2;
    }
    else snd_sfx_stop(vchannel[c].aica_chn);
}
/* canal de la AICA ya terminado (los efectos sin bucle acaban solos): se marca libre */
static void compat_aica_expire(int c)
{
    if(vchannel[c].active && vchannel[c].aica && vchannel[c].aica_end && timer_ms_gettime64() >= vchannel[c].aica_end)
    {
        vchannel[c].active = 0;
    }
}
static int sound_play_sample_dc(int samplenum, unsigned int priority, int lvolume, int rvolume, unsigned int speed, int loop);
unsigned dc_sfx_us = 0, dc_sfx_n = 0;     /* medida: tiempo en arrancar efectos por cuadro */
int sound_play_sample(int samplenum, unsigned int priority, int lvolume, int rvolume, unsigned int speed)
{
    extern int dc_profile;
    uint64 t0;
    int r;
    if(!dc_profile) return sound_play_sample_dc(samplenum, priority, lvolume, rvolume, speed, 0);
    t0 = timer_us_gettime64();
    r = sound_play_sample_dc(samplenum, priority, lvolume, rvolume, speed, 0);
    dc_sfx_us += (unsigned)(timer_us_gettime64() - t0);
    dc_sfx_n++;
    return r;
}
static int sound_play_sample_dc(int samplenum, unsigned int priority, int lvolume, int rvolume, unsigned int speed, int loop)
#else
int sound_play_sample(int samplenum, unsigned int priority, int lvolume, int rvolume, unsigned int speed)
#endif
{

    int i;
    unsigned int prio_low;
    int channel;

    if(!mixing_inited)
    {
        return -1;
    }
    if(samplenum < 0 || samplenum >= sound_cached)
    {
        return -1;
    }
    if(speed < 1)
    {
        speed = 100;
    }
    if(!soundcache[samplenum].sample.sampleptr &&
            !sound_reload_sample(samplenum))
    {
        return -1;
    }

    // Try to find unused SFX channel
    channel = -1;
    for(i = 0; i < max_channels; i++)
    {
#ifdef DC
        compat_aica_expire(i);
#endif
        if(!vchannel[i].active)
        {
            channel = i;
        }
    }

    if(channel == -1)
    {
        // Find SFX channel with lowest current priority
        for(i = 0, prio_low = 0xFFFFFFFF; i < max_channels; i++)
        {
            if(vchannel[i].priority < prio_low)
            {
                channel = i;
                prio_low = vchannel[i].priority;
            }
        }
        if(prio_low > priority)
        {
            return -1;
        }
    }

    if(lvolume < 0)
    {
        lvolume = 0;
    }
    if(rvolume < 0)
    {
        rvolume = 0;
    }
    if(lvolume > MAXVOLUME)
    {
        lvolume = MAXVOLUME;
    }
    if(rvolume > MAXVOLUME)
    {
        rvolume = MAXVOLUME;
    }

#ifdef DC
    compat_chan_stop(channel);                          /* el canal que se reutiliza */
    vchannel[channel].aica = 0;
    if(soundcache[samplenum].sample.aica == 2)
    {
        /* efecto largo: a un stream ADPCM libre (si los dos estan ocupados, no suena: contado) */
        samplestruct *sm = &soundcache[samplenum].sample;
        int s, vol = (lvolume > rvolume ? lvolume : rvolume) * DC_FX_VOL / MAXVOLUME;
        if(loop)
        {
            compat_lfx_noloop++;        /* sin cuerpo de bucle: suena una vez */
            loop = 0;
        }
        for(s = 0; s < LFX_MAX; s++) if(!lfx[s].state && !lfx[s].cmd) break;
        if(s >= LFX_MAX)
        {
            /* los tres ocupados: se sustituye el mas antiguo que no este en bucle (nunca un ambiente) */
            int k, best = -1;
            for(k = 0; k < LFX_MAX; k++)
                if(!lfx[k].loop && (best < 0 || lfx[k].started < lfx[best].started)) best = k;
            if(best < 0)
            {
                compat_lfx_busy++;
                return -1;
            }
            if(lfx[best].owner >= 0 && lfx[best].owner < max_channels && vchannel[lfx[best].owner].aica == 2 &&
               vchannel[lfx[best].owner].aica_chn == best)
                vchannel[lfx[best].owner].active = 0;
            lfx_stop_wait(best);
            compat_lfx_replaced++;
            s = best;
        }
        lfx[s].started = timer_ms_gettime64();
        lfx[s].owner = channel;
        lfx[s].data = (const unsigned char *)sm->sampleptr;
        lfx[s].bytes = sm->soundlen / 2;
        lfx[s].loop = loop;
        lfx[s].freq = sm->frequency * (int)speed / 100;
        lfx[s].vol = vol > 255 ? 255 : vol;
        lfx[s].pan = (lvolume + rvolume) ? 128 + (rvolume - lvolume) * 127 / (lvolume + rvolume) : 128;
        lfx[s].cmd = 1;
        compat_lfx_plays++;
        vchannel[channel].samplenum = samplenum;
        vchannel[channel].aica = 2;
        vchannel[channel].aica_chn = s;
        vchannel[channel].aica_freq = lfx[s].freq > 0 ? lfx[s].freq : 1;
        vchannel[channel].aica_start = timer_ms_gettime64();
        vchannel[channel].aica_end = loop ? 0 : vchannel[channel].aica_start + (unsigned long long)sm->soundlen * 1000 / vchannel[channel].aica_freq + 1;
        vchannel[channel].volume[0] = lvolume;
        vchannel[channel].volume[1] = rvolume;
        vchannel[channel].priority = priority;
        vchannel[channel].channels = 1;
        vchannel[channel].active = loop ? CHANNEL_LOOPING : CHANNEL_PLAYING;
        vchannel[channel].paused = 0;
        vchannel[channel].playid = ++sample_play_id;
        return channel;
    }
    if(soundcache[samplenum].sample.aica)
    {
        sfx_play_data_t d;
        samplestruct *sm = &soundcache[samplenum].sample;
        int vol = (lvolume > rvolume ? lvolume : rvolume) * DC_FX_VOL / MAXVOLUME;
        int ac;
        memset(&d, 0, sizeof(d));
        d.chn = -1;
        d.idx = sm->aica_hnd;
        d.vol = vol > 255 ? 255 : vol;
        d.pan = (lvolume + rvolume) ? 128 + (rvolume - lvolume) * 127 / (lvolume + rvolume) : 128;
        d.loop = loop;
        d.freq = sm->frequency * (int)speed / 100;
        ac = snd_sfx_play_ex(&d);
        if(ac < 0)
        {
            return -1;
        }
        vchannel[channel].samplenum = samplenum;
        vchannel[channel].aica = 1;
        vchannel[channel].aica_chn = ac;
        vchannel[channel].aica_freq = d.freq > 0 ? d.freq : 1;
        vchannel[channel].aica_start = timer_ms_gettime64();
        vchannel[channel].aica_end = loop ? 0 : vchannel[channel].aica_start + (unsigned long long)sm->soundlen * 1000 / vchannel[channel].aica_freq + 1;
        vchannel[channel].volume[0] = lvolume;
        vchannel[channel].volume[1] = rvolume;
        vchannel[channel].priority = priority;
        vchannel[channel].channels = sm->channels;
        vchannel[channel].active = loop ? CHANNEL_LOOPING : CHANNEL_PLAYING;
        vchannel[channel].paused = 0;
        vchannel[channel].playid = ++sample_play_id;
        return channel;
    }
#endif
    vchannel[channel].samplenum = samplenum;
    // Prevent samples from being played at EXACT same point
    vchannel[channel].fp_samplepos = INT_TO_FIX((channel * 4) % soundcache[samplenum].sample.soundlen);
    vchannel[channel].fp_period = (INT_TO_FIX(1) * speed / 100) * soundcache[samplenum].sample.frequency / playfrequency;
    vchannel[channel].volume[0] = lvolume;
    vchannel[channel].volume[1] = rvolume;
    vchannel[channel].priority = priority;
    vchannel[channel].channels = soundcache[samplenum].sample.channels;
    vchannel[channel].active = CHANNEL_PLAYING;
    vchannel[channel].paused = 0;
    vchannel[channel].playid = ++sample_play_id;

    return channel;
}

int sound_loop_sample(int samplenum, unsigned int priority, int lvolume, int rvolume, unsigned int speed)
{
#ifdef DC
    int ch = sound_play_sample_dc(samplenum, priority, lvolume, rvolume, speed, 1);
#else
    int ch = sound_play_sample(samplenum, priority, lvolume, rvolume, speed);
#endif
    if(ch >= 0)
    {
        vchannel[ch].active = CHANNEL_LOOPING;
    }
    return ch;
}

int sound_query_channel(int playid)
{
    int i;
    for(i = 0; i < max_channels; i++)
    {
#ifdef DC
        compat_aica_expire(i);
#endif
        if(vchannel[i].playid == playid && vchannel[i].active)
        {
            return i;
        }
    }
    return -1;
}

void sound_stop_sample(int channel)
{
    if(channel < 0 || channel >= max_channels)
    {
        return;
    }
#ifdef DC
    compat_chan_stop(channel);
#endif
    vchannel[channel].active = 0;
}

void sound_stopall_sample()
{
    int channel;
    for(channel = 0; channel < max_channels; channel++)
    {
#ifdef DC
        compat_chan_stop(channel);
#endif
        vchannel[channel].active = 0;
    }
}

void sound_pause_sample(int toggle)
{
    int channel;
    for(channel = 0; channel < max_channels; channel++)
    {
#ifdef DC
        /* la AICA no pausa un efecto: al pausar se cortan (los efectos son cortos) */
        if(toggle && vchannel[channel].active && vchannel[channel].aica)
        {
            compat_chan_stop(channel);
            vchannel[channel].active = 0;
        }
#endif
        vchannel[channel].paused = toggle;
    }
}

void sound_volume_sample(int channel, int lvolume, int rvolume)
{
    if(channel < 0 || channel >= max_channels)
    {
        return;
    }
    if(lvolume < 0)
    {
        lvolume = 0;
    }
    if(rvolume < 0)
    {
        rvolume = 0;
    }
    if(lvolume > MAXVOLUME)
    {
        lvolume = MAXVOLUME;
    }
    if(rvolume > MAXVOLUME)
    {
        rvolume = MAXVOLUME;
    }
    vchannel[channel].volume[0] = lvolume;
    vchannel[channel].volume[1] = rvolume;
}

int sound_getpos_sample(int channel)
{
    if(channel < 0 || channel >= max_channels)
    {
        return 0;
    }
#ifdef DC
    if(vchannel[channel].aica)
    {
        unsigned long long ms = timer_ms_gettime64() - vchannel[channel].aica_start;
        int pos = (int)(ms * vchannel[channel].aica_freq / 1000);
        int len = soundcache[vchannel[channel].samplenum].sample.soundlen;
        return len > 0 ? pos % len : 0;
    }
#endif
    return FIX_TO_INT(vchannel[channel].fp_samplepos);
}

//////////////////////////////// ADPCM music ////////////////////////////////

static int adpcm_handle = -1;
static unsigned char *adpcm_inbuf;
static int music_looping = 0;
static int music_atend = 0;
#define	BOR_MUSIC_VERSION_MONO   0x00010000
#define	BOR_MUSIC_VERSION_STEREO 0x00010001
#define	BOR_IDENTIFIER "BOR music"

#ifndef DC
#pragma pack (1)
#endif

typedef struct
{
    char	identifier[16];
    char	artist[64];
    char	title[64];
    unsigned int	version;
    int		frequency;
    int		channels;
    int		datastart;
} bor_header;

#ifndef DC
#pragma pack (4)
#endif

static bor_header borhead;
static short loop_valprev[2];
static char loop_index[2];
static int loop_state_set;
static u32 loop_offset;

#ifdef DC
/* compat-musica: el relleno de la musica leia 8 KB del GD en el hilo del juego cada ~0,75 s y paraba el
   cuadro ~32 ms (medido). Un hilo de prioridad baja lee el fichero en bloques de 32 KB por delante de lo
   que suena (los 2 siguientes y el bloque al que vuelve el bucle); el relleno copia de RAM. Si un bloque
   no ha llegado a tiempo se lee como antes (contado en mr_misses). */
#include <kos/mutex.h>
#include <kos/sem.h>
#include <kos/thread.h>
#include <malloc.h>
#define MR_BLK   (32 * 1024)
#define MR_SLOTS 4
typedef struct { int blk; volatile int state; int len; unsigned char *data; } mr_slot_t;   /* 0 vacio 1 leyendo 2 listo */
static mr_slot_t mr[MR_SLOTS];
static int mr_h = -1, mr_size = 0, mr_pos = 0, mr_loopblk = -1, mr_gen = 0, mr_up = 0;
int mr_misses = 0, mr_prefetched = 0;
static mutex_t mr_meta = MUTEX_INITIALIZER, mr_io = MUTEX_INITIALIZER;
static semaphore_t mr_sem;

static int mr_has(int b)
{
    int i;
    for(i = 0; i < MR_SLOTS; i++) if(mr[i].state && mr[i].blk == b) return 1;
    return 0;
}

static void *mr_thread(void *arg)
{
    (void)arg;
    for(;;)
    {
        sem_wait(&mr_sem);
        for(;;)
        {
            int cur, want[4], k, i, target = -1, victim = -1, gen, n, at;
            mutex_lock(&mr_meta);
            if(mr_h < 0) { mutex_unlock(&mr_meta); break; }
            cur = mr_pos / MR_BLK;
            want[0] = cur; want[1] = cur + 1; want[2] = cur + 2; want[3] = mr_loopblk;
            for(k = 0; k < 4; k++)
                if(want[k] >= 0 && want[k] * MR_BLK < mr_size && !mr_has(want[k])) { target = want[k]; break; }
            if(target >= 0)
                for(i = 0; i < MR_SLOTS && victim < 0; i++)
                {
                    if(mr[i].state == 1) continue;
                    if(mr[i].state == 2)
                    {
                        for(k = 0; k < 4; k++) if(mr[i].blk == want[k]) break;
                        if(k < 4) continue;     /* aun hace falta */
                    }
                    victim = i;
                }
            if(target < 0 || victim < 0) { mutex_unlock(&mr_meta); break; }
            mr[victim].state = 1;
            mr[victim].blk = target;
            gen = mr_gen;
            mutex_unlock(&mr_meta);
            at = target * MR_BLK;
            n = mr_size - at;
            if(n > MR_BLK) n = MR_BLK;
            mutex_lock(&mr_io);
            if(seekpackfile(mr_h, at, SEEK_SET) == at) n = readpackfile(mr_h, mr[victim].data, n);
            else n = -1;
            mutex_unlock(&mr_io);
            mutex_lock(&mr_meta);
            if(gen != mr_gen || n <= 0) mr[victim].state = 0;
            else { mr[victim].len = n; mr[victim].state = 2; mr_prefetched++; }
            mutex_unlock(&mr_meta);
        }
    }
    return NULL;
}

static void mr_close(void)
{
    int i, busy;
    if(mr_h < 0) return;
    mutex_lock(&mr_meta);
    mr_h = -1;
    mr_gen++;
    mutex_unlock(&mr_meta);
    do      /* el hilo puede estar leyendo: no se cierra el fichero hasta que suelte */
    {
        busy = 0;
        mutex_lock(&mr_meta);
        for(i = 0; i < MR_SLOTS; i++) if(mr[i].state == 1) busy = 1;
        mutex_unlock(&mr_meta);
        if(busy) thd_sleep(2);
    } while(busy);
    for(i = 0; i < MR_SLOTS; i++) mr[i].state = 0;
}

static void mr_open(int h, int loopat)
{
    int i, p;
    mr_close();
    if(!mr_up)
    {
        kthread_t *t;
        for(i = 0; i < MR_SLOTS; i++) mr[i].data = memalign(32, MR_BLK);
        for(i = 0; i < MR_SLOTS; i++) if(!mr[i].data) return;      /* sin RAM: como antes */
        sem_init(&mr_sem, 0);
        t = thd_create(1, mr_thread, NULL);
        if(!t) return;
        thd_set_prio(t, PRIO_DEFAULT + 2);
        mr_up = 1;
    }
    p = seekpackfile(h, 0, SEEK_CUR);
    mutex_lock(&mr_meta);
    mr_size = seekpackfile(h, 0, SEEK_END);
    seekpackfile(h, p, SEEK_SET);
    mr_pos = p;
    mr_loopblk = loopat / MR_BLK;
    mr_gen++;
    mr_h = h;
    mutex_unlock(&mr_meta);
    sem_signal(&mr_sem);
}

static int mr_read(int h, void *dst, int len)
{
    int done = 0;
    if(h != mr_h) return readpackfile(h, dst, len);
    while(done < len && mr_pos < mr_size)
    {
        int blk = mr_pos / MR_BLK, off = mr_pos % MR_BLK, k, i, loading = 0;
        mr_slot_t *s = NULL;
        mutex_lock(&mr_meta);
        for(i = 0; i < MR_SLOTS; i++)
            if(mr[i].blk == blk && mr[i].state)
            {
                if(mr[i].state == 2) s = &mr[i];
                else loading = 1;
            }
        if(s && off < s->len)
        {
            k = s->len - off;
            if(k > len - done) k = len - done;
            memcpy((char *)dst + done, s->data + off, k);
            mr_pos += k;
            done += k;
            mutex_unlock(&mr_meta);
            continue;
        }
        mutex_unlock(&mr_meta);
        if(loading) { thd_sleep(1); continue; }
        /* no esta: se lee ahora, como antes */
        mr_misses++;
        k = len - done;
        if(k > MR_BLK - off) k = MR_BLK - off;
        mutex_lock(&mr_io);
        if(seekpackfile(h, mr_pos, SEEK_SET) == mr_pos) k = readpackfile(h, (char *)dst + done, k);
        else k = -1;
        mutex_unlock(&mr_io);
        if(k <= 0) break;
        mr_pos += k;
        done += k;
    }
    sem_signal(&mr_sem);
    return done;
}

static int mr_seek(int h, int off, int whence)
{
    if(h != mr_h) return seekpackfile(h, off, whence);
    mutex_lock(&mr_meta);
    if(whence == SEEK_SET) mr_pos = off;
    else if(whence == SEEK_CUR) mr_pos += off;
    else mr_pos = mr_size + off;
    if(mr_pos < 0) mr_pos = 0;
    if(mr_pos > mr_size) mr_pos = mr_size;
    off = mr_pos;
    mutex_unlock(&mr_meta);
    sem_signal(&mr_sem);
    return off;
}
#define MUS_READ(h, b, l)  mr_read(h, b, l)
#define MUS_SEEK(h, o, w)  mr_seek(h, o, w)
#else
#define MUS_READ(h, b, l)  readpackfile(h, b, l)
#define MUS_SEEK(h, o, w)  seekpackfile(h, o, w)
#endif

void sound_close_adpcm()
{

    int i;

    // Prevent any further access by the ISR
    musicchannel.active = 0;
    for(i = 0; i < MUSIC_NUM_BUFFERS; i++)
    {
        musicchannel.fp_playto[i] = 0;
    }

    // Close file...
#ifdef DC
    mr_close();
#endif
    if(adpcm_handle >= 0)
    {
        closepackfile(adpcm_handle);
    }
    adpcm_handle = -1;

    if(adpcm_inbuf != NULL)
    {
        free(adpcm_inbuf);
        adpcm_inbuf = NULL;
    }

    for(i = 0; i < MUSIC_NUM_BUFFERS; i++)
    {
        if(musicchannel.buf[i] != NULL)
        {
            free(musicchannel.buf[i]);
            musicchannel.buf[i] = NULL;
        }
    }

    memset(&musicchannel, 0, sizeof(musicchannelstruct));
    memset(&borhead, 0, sizeof(bor_header));

    adpcm_reset();
    loop_valprev[0] = loop_valprev[1] = 0;
    loop_index[0] = loop_index[1] = 0;
    loop_state_set = 0;
}

int sound_open_adpcm(char *filename, char *packname, int volume, int loop, u32 music_offset)
{

    int i;

    if(!mixing_inited)
    {
        return 0;
    }
    if(!mixing_active)
    {
        return 0;
    }

    sound_close_music();

    // Open file, etcetera
    adpcm_handle = openpackfile(filename, packname);
    if(adpcm_handle < 0)
    {
        return 0;
    }

    // Read header
    if(readpackfile(adpcm_handle, &borhead, sizeof(bor_header)) != sizeof(bor_header))
    {
        goto error_exit;
    }

    borhead.version = SwapLSB32(borhead.version);
    borhead.frequency = SwapLSB32(borhead.frequency);
    borhead.channels = SwapLSB32(borhead.channels);
    borhead.datastart = SwapLSB32(borhead.datastart);

    // Is it really a BOR music file?
    if(strncmp(borhead.identifier, BOR_IDENTIFIER, 16) != 0)
    {
        goto error_exit;
    }

    // Can I play it?
    if((borhead.version != BOR_MUSIC_VERSION_MONO && borhead.version != BOR_MUSIC_VERSION_STEREO) ||
            (borhead.channels != 1 && borhead.channels != 2) ||
            borhead.frequency < 11025 || borhead.frequency > 44100)
    {
        goto error_exit;
    }
    // Seek to beginning of data
    if(seekpackfile(adpcm_handle, borhead.datastart, SEEK_SET) != borhead.datastart)
    {
        goto error_exit;
    }

    memset(&musicchannel, 0, sizeof(musicchannelstruct));

    musicchannel.fp_period = INT_TO_FIX(borhead.frequency) / playfrequency;
    musicchannel.volume[0] = volume;
    musicchannel.volume[1] = volume;
    musicchannel.channels = borhead.channels;
    music_looping = loop;
    music_atend = 0;

    adpcm_inbuf = malloc(MUSIC_BUF_SIZE / 2);
    if(adpcm_inbuf == NULL)
    {
        goto error_exit;
    }

    for(i = 0; i < MUSIC_NUM_BUFFERS; i++)
    {
        musicchannel.buf[i] = malloc(MUSIC_BUF_SIZE * sizeof(short));
        if(musicchannel.buf[i] == NULL)
        {
            goto error_exit;
        }
        memset(musicchannel.buf[i], 0, MUSIC_BUF_SIZE * sizeof(short));
    }

    loop_offset = music_offset;
    music_type = 0;
#ifdef DC
    mr_open(adpcm_handle, borhead.datastart + loop_offset);
#endif

    return 1;
error_exit:
    sound_close_music();
    closepackfile(adpcm_handle);
    return 0;
}

void sound_update_adpcm()
{

    int samples, readsamples, samples_to_read;
    short *outptr;
    int i, j;

    if((adpcm_handle < 0) || (music_type != 0))
    {
        return;
    }
    if(!mixing_inited || !mixing_active)
    {
        sound_close_music();
        return;
    }
    if(musicchannel.paused)
    {
        return;
    }


    // Just to be sure: check if all goes well...
    for(i = 0; i < MUSIC_NUM_BUFFERS; i++)
    {
        if(musicchannel.fp_playto[i] > INT_TO_FIX(MUSIC_BUF_SIZE))
        {
            musicchannel.fp_playto[i] = 0;
            return;
        }
    }


    // Need to update?
    for(j = 0, i = musicchannel.playing_buffer + 1; j < MUSIC_NUM_BUFFERS; j++, i++)
    {
        i %= MUSIC_NUM_BUFFERS;

        if(musicchannel.fp_playto[i] == 0)
        {
            // Buffer needs to be filled

            samples = 0;
            outptr = musicchannel.buf[i];

            if(!music_looping)
            {
                if(music_atend)
                {
                    // Close file when done playing all buffers
                    if(!musicchannel.active)
                    {
                        sound_close_music();
                        return;
                    }
                }
                else
                {
                    readsamples = MUS_READ(adpcm_handle, adpcm_inbuf, MUSIC_BUF_SIZE / 2) * 2;
                    if(readsamples <= 0)
                    {
                        // EOF
                        music_atend = 1;
                        return;
                    }
                    // Play this bit
                    adpcm_decode(adpcm_inbuf, outptr, readsamples / 2, musicchannel.channels);
                    samples = readsamples;
                }
            }
            else while(samples < MUSIC_BUF_SIZE)
                {
                    samples_to_read = MUSIC_BUF_SIZE - samples;
                    if(!loop_state_set && MUS_SEEK(adpcm_handle, 0, SEEK_CUR) <= (borhead.datastart + loop_offset) && MUS_SEEK(adpcm_handle, 0, SEEK_CUR) > (borhead.datastart + loop_offset - samples_to_read / 2))
                    {
                        readsamples = MUS_READ(adpcm_handle, adpcm_inbuf, borhead.datastart + loop_offset - MUS_SEEK(adpcm_handle, 0, SEEK_CUR)) * 2;
                        adpcm_decode(adpcm_inbuf, outptr, readsamples / 2, musicchannel.channels);
                        loop_valprev[0] = adpcm_valprev(0);
                        loop_index[0] = adpcm_index(0);
                        if(musicchannel.channels == SOUND_STEREO)
                        {
                            loop_valprev[1] = adpcm_valprev(1);
                            loop_index[1] = adpcm_index(1);
                        }
                        loop_state_set = 1;
                        outptr += readsamples;
                        samples += readsamples;
                    }
                    else
                    {
                        readsamples = MUS_READ(adpcm_handle, adpcm_inbuf, samples_to_read / 2) * 2;
                        if(readsamples < 0)
                        {
                            // Error
                            sound_close_music();
                            return;
                        }
                        if(readsamples)
                        {
                            adpcm_decode(adpcm_inbuf, outptr, readsamples / 2, musicchannel.channels);
                            outptr += readsamples;
                            samples += readsamples;
                        }
                        if(readsamples < samples_to_read)
                        {
                            // At start of data already?
                            if(MUS_SEEK(adpcm_handle, 0, SEEK_CUR) == borhead.datastart)
                            {
                                // Must be some error
                                sound_close_music();
                                return;
                            }
                            // Seek to beginning of data
                            if(MUS_SEEK(adpcm_handle, borhead.datastart + loop_offset, SEEK_SET) != borhead.datastart + loop_offset)
                            {
                                sound_close_music();
                                return;
                            }
                            // Reset decoder
                            adpcm_loop_reset(0, loop_valprev[0], loop_index[0]);
                            if(musicchannel.channels == SOUND_STEREO)
                            {
                                adpcm_loop_reset(1, loop_valprev[1], loop_index[1]);
                            }
                        }
                    }
                }
            // Activate
            musicchannel.fp_playto[i] = INT_TO_FIX(samples);
            if(!musicchannel.active)
            {
                musicchannel.playing_buffer = i;
                musicchannel.active = 1;
            }
        }
    }
}

void sound_adpcm_tempo(int music_tempo)
{
    musicchannel.fp_period = (INT_TO_FIX(1) * music_tempo / 100) * borhead.frequency / playfrequency;
}

int sound_query_adpcm(char *artist, char *title)
{
    if(adpcm_handle < 0)
    {
        return 0;
    }
    if(artist)
    {
        strcpy(artist, borhead.artist);
    }
    if(title)
    {
        strcpy(title, borhead.title);
    }
    return 1;
}

/////////////////////////// Ogg Vorbis decoding ///////////////////////////////
// Plombo's Ogg Vorbis decoder for OpenBOR. Uses libvorbisfile or libvorbisidec.

#if TREMOR || DC
#define ov_decode(vf,buffer,length,bitstream) ov_read(vf,buffer,length,bitstream)
#else
#define ov_decode(vf,buffer,length,bitstream) ov_read(vf,buffer,length,0,2,1,bitstream)
#endif

OggVorbis_File *oggfile;
vorbis_info *stream_info;
int current_section, ogg_handle;

// I/O functions used by libvorbisfile
size_t readpackfile_callback(void *buf, size_t len, size_t nmembers, int *handle)
{
    return readpackfile(*handle, buf, (int)(len * nmembers));
}
int closepackfile_callback(void *ptr)
{
#ifdef VERBOSE
    printf ("closepack cb %d\n", *(int *)ptr);
#endif

    return closepackfile(*(int *)ptr);
}
int seekpackfile_callback(int *handle, ogg_int64_t offset, int whence)
{
    return seekpackfile(*handle, (int)offset, whence);
}
int tellpackfile_callback(int *handle)
{
    return seekpackfile(*handle, 0, SEEK_CUR);
}

void sound_close_ogg()
{
    int i;

    ov_clear(oggfile);
    free(oggfile);
    oggfile = NULL;
    music_type = -1;

    for(i = 0; i < MUSIC_NUM_BUFFERS; i++)
    {
        if(musicchannel.buf[i] != NULL)
        {
            free(musicchannel.buf[i]);
            musicchannel.buf[i] = NULL;
        }
    }

    memset(&musicchannel, 0, sizeof(musicchannelstruct));
}

int sound_open_ogg(char *filename, char *packname, int volume, int loop, u32 music_offset)
{

    int i;

    static ov_callbacks ogg_callbacks =
    {
        (size_t ( *)(void *, size_t, size_t, void *))  readpackfile_callback,
        (int ( *)(void *, ogg_int64_t, int))           seekpackfile_callback,
        (int ( *)(void *))                             closepackfile_callback,
        (long ( *)(void *))                            tellpackfile_callback
    };

    if(!mixing_inited)
    {
        return 0;
    }
    if(!mixing_active)
    {
        return 0;
    }

    sound_close_music();
#ifdef VERBOSE
    printf("trying to open OGG file %s from %s, vol %d, loop %d, ofs %u\n", filename, packname, volume, loop, music_offset);
#endif
    // Open file, etcetera
    ogg_handle = openpackfile(filename, packname);
#ifdef VERBOSE
    printf ("ogg handle %d\n", ogg_handle);
#endif
    if(ogg_handle < 0)
    {
#ifdef VERBOSE
        printf("couldn't get handle\n");
#endif
        return 0;
    }
    oggfile = malloc(sizeof(OggVorbis_File));
    if (ov_open_callbacks(&ogg_handle, oggfile, NULL, 0, ogg_callbacks) != 0)
    {
#ifdef VERBOSE
        printf("ov_open_callbacks failed\n");
#endif
        goto error_exit;
    }
    // Can I play it?
    stream_info = ov_info(oggfile, -1);
    if((stream_info->channels != 1 && stream_info->channels != 2) ||
            stream_info->rate < 11025 || stream_info->rate > 44100)
    {
        sound_close_ogg();
#ifdef VERBOSE
        printf("NOT can i play it\n");
#endif

        goto error_exit;
    }

    memset(&musicchannel, 0, sizeof(musicchannelstruct));

    musicchannel.fp_period = INT_TO_FIX(stream_info->rate) / playfrequency;
    musicchannel.volume[0] = volume;
    musicchannel.volume[1] = volume;
    musicchannel.channels = stream_info->channels;
    music_looping = loop;
    music_atend = 0;

    for(i = 0; i < MUSIC_NUM_BUFFERS; i++)
    {
        musicchannel.buf[i] = malloc(MUSIC_BUF_SIZE * sizeof(short));
        if(musicchannel.buf[i] == NULL)
        {
            sound_close_ogg();
#ifdef VERBOSE
            printf("buf is null\n");
#endif
            goto error_exit;
        }
        memset(musicchannel.buf[i], 0, MUSIC_BUF_SIZE * sizeof(short));
    }

    loop_offset = music_offset;
    music_type = 1;

#ifdef VERBOSE
    printf("ogg is opened\n");
#endif
    return 1;

error_exit:
    closepackfile(ogg_handle);
    return 0;

}

void sound_update_ogg()
{

    int samples, readsamples, samples_to_read;
    short *outptr;
    int i, j;

    if(!mixing_inited || !mixing_active)
    {
        sound_close_music();
        return;
    }
    if(musicchannel.paused)
    {
        return;
    }

    // Just to be sure: check if all goes well...
    for(i = 0; i < MUSIC_NUM_BUFFERS; i++)
    {
        if(musicchannel.fp_playto[i] > INT_TO_FIX(MUSIC_BUF_SIZE))
        {
            musicchannel.fp_playto[i] = 0;
            return;
        }
    }


    // Need to update?
    for(j = 0, i = musicchannel.playing_buffer + 1; j < MUSIC_NUM_BUFFERS; j++, i++)
    {
        i %= MUSIC_NUM_BUFFERS;

        if(musicchannel.fp_playto[i] == 0)
        {
            // Buffer needs to be filled

            samples = 0;
            outptr = musicchannel.buf[i];

            if(!music_looping)
            {
                if(music_atend)
                {
                    // Close file when done playing all buffers
                    if(!musicchannel.active)
                    {
                        sound_close_music();
                        return;
                    }
                }
                else while(samples < MUSIC_BUF_SIZE)
                    {
                        readsamples = ov_decode(oggfile, (char *)outptr, 2 * (MUSIC_BUF_SIZE - samples), &current_section) / 2;
                        if (readsamples == 0)
                        {
                            music_atend = 1;
                            return;
                        }
                        else if (readsamples < 0)
                        {
                            sound_close_music();
                            return;
                        }
                        outptr += readsamples;
                        samples += readsamples;
                    }
            }
            else while(samples < MUSIC_BUF_SIZE)
                {
                    samples_to_read = MUSIC_BUF_SIZE - samples;
                    readsamples = ov_decode(oggfile, (char *)outptr, 2 * samples_to_read, &current_section) / 2;
                    if(readsamples < 0)
                    {
                        // Error
                        sound_close_music();
                        return;
                    }
                    else if(readsamples > 0)
                    {
                        outptr += readsamples;
                        samples += readsamples;
                    }
                    else if(readsamples < samples_to_read)
                    {
                        // At start of data already?
                        if(ov_pcm_tell(oggfile) == 0)
                        {
                            // Must be some error
                            sound_close_music();
                            return;
                        }
                        // Seek to beginning of data
                        if(ov_pcm_seek(oggfile, loop_offset) != 0)
                        {
                            sound_close_music();
                            return;
                        }
                    }
                }
            // Activate
            musicchannel.fp_playto[i] = INT_TO_FIX(samples);
            if(!musicchannel.active)
            {
                musicchannel.playing_buffer = i;
                musicchannel.active = 1;
            }
        }
    }
}

void sound_ogg_tempo(int music_tempo)
{
    musicchannel.fp_period = (INT_TO_FIX(1) * music_tempo / 100) * stream_info->rate / playfrequency;
}

int sound_query_ogg(char *artist, char *title)
{
    int i;
    char *current;
    vorbis_comment *comment = ov_comment(oggfile, -1);

    if (!artist || !title)
    {
        return 1;
    }

    for(i = 0; i < comment->comments; i++)
    {
        current = comment->user_comments[i];
        if (strncmp("ARTIST=", current, 7) == 0)
        {
            strcpy(artist, current + 7);
        }
        else if (strncmp("TITLE=", current, 6) == 0)
        {
            strcpy(title, current + 6);
        }
    }

    return 1;
}

/////////////////////////////// INIT / EXIT //////////////////////////////////

int sound_open_music(char *filename, char *packname, int volume, int loop, u32 music_offset)
{
    static char fnam[128];
#ifdef VERBOSE
    printf("trying to open music file %s from %s, vol %d, loop %d, ofs %u\n", filename, packname, volume, loop, music_offset);
#endif
    // try opening filename exactly as specified
    if(sound_open_adpcm(filename, packname, volume, loop, music_offset))
    {
        return 1;
    }
    if(sound_open_ogg(filename, packname, volume, loop, music_offset))
    {
        return 1;
    }

    // handle adding an extension to the filename
    sprintf(fnam, "%s.bor", filename);
    if(sound_open_adpcm(fnam, packname, volume, loop, music_offset))
    {
        return 1;
    }
    sprintf(fnam, "%s.ogg", filename);
    if(sound_open_ogg(fnam, packname, volume, loop, music_offset))
    {
        return 1;
    }
    sprintf(fnam, "%s.oga", filename);
    if(sound_open_ogg(fnam, packname, volume, loop, music_offset))
    {
        return 1;
    }

    return 0;
}

void sound_close_music()
{
    switch(music_type)
    {
    case 0:
        sound_close_adpcm();
        break;
    case 1:
        sound_close_ogg();
    }
    music_type = -1;
}

unsigned dc_music_us = 0;      /* medida: tiempo en rellenar la musica por cuadro */
void sound_update_music()
{
    extern int dc_profile;
    uint64 t0 = dc_profile ? timer_us_gettime64() : 0;
    switch(music_type)
    {
    case 0:
        sound_update_adpcm();
        break;
    case 1:
        sound_update_ogg();
    }
    if(dc_profile) dc_music_us += (unsigned)(timer_us_gettime64() - t0);
}

int sound_query_music(char *artist, char *title)
{
    switch(music_type)
    {
    case 0:
        return sound_query_adpcm(artist, title);
    case 1:
        return sound_query_ogg(artist, title);
    default:
        return 0;
    }
}

void sound_music_tempo(int music_tempo)
{

    switch(music_type)
    {
    case 0:
        sound_adpcm_tempo(music_tempo);
        break;
    case 1:
        sound_ogg_tempo(music_tempo);
    }
}

void sound_volume_music(int left, int right)
{
    if(left < 0)
    {
        left = 0;
    }
    if(right < 0)
    {
        right = 0;
    }
    if(left > MAXVOLUME * 8)
    {
        left = MAXVOLUME * 8;
    }
    if(right > MAXVOLUME * 8)
    {
        right = MAXVOLUME * 8;
    }
    musicchannel.volume[0] = left;
    musicchannel.volume[1] = right;
}

void sound_pause_music(int toggle)
{
    musicchannel.paused = toggle;
}

void sound_stop_playback()
{
    int i;
    if(!mixing_inited)
    {
        return;
    }
    if(!mixing_active)
    {
        return;
    }
    sound_close_music();
    for(i = 0; i < max_channels; i++)
    {
        sound_stop_sample(i);
    }
    SB_playstop();
    mixing_active = 0;
}

int sound_start_playback(int bits, int frequency)
{
    int i;

    if(!mixing_inited)
    {
        return 0;
    }

    sound_stop_playback();

    if(bits != 8 && bits != 16)
    {
        return 0;
    }
    if(frequency != 11025 && frequency != 22050 && frequency != 44100)
    {
        return 0;
    }

#if WIN || LINUX || DARWIN || SYMBIAN
    playbits = bits;
    playfrequency = frequency;
#elif WII
    // Wii only supports 16 bit 32000/48000
    bits = 16;
    frequency = 48000;
    playbits = bits;
    playfrequency = frequency;
#else
    // Most consoles support natively 16/44100
    bits = 16;
    frequency = 44100;
    playbits = bits;
    playfrequency = frequency;
#endif

    hard_shift = 0;
    if(frequency == 22050)
    {
        hard_shift = 1;
    }
    if(frequency == 44100)
    {
        hard_shift = 2;
    }

    dmamixpos = PREMIX_SIZE << hard_shift;
    for(i = 0; i < max_channels; i++)
    {
        sound_stop_sample(i);
    }
    SB_playstop();
    if(!SB_playstart(playbits, playfrequency))
    {
        return 0;
    }

    mixing_active = 1;
    samplesplayed = 0;
    return 1;
}

// Stop everything and free used memory
void sound_exit()
{

    sound_stop_playback();
    sound_unload_all_samples();

    if(mixbuf != NULL)
    {
        free(mixbuf);
        mixbuf = NULL;
    }

#ifdef PSP
    SB_exit();
#endif
#ifdef XBOX
    if(DMAbuf8 != NULL)
    {
        free(DMAbuf8);
        DMAbuf8 = NULL;
    }
#endif

    mixing_inited = 0;
}

// Find and initialize SoundBlaster, allocate memory, initialize tables...
int sound_init(int channels)
{
    int i;

    if(channels < 2)
    {
        channels = 2;
    }
    if(channels > MAX_CHANNELS)
    {
        channels = MAX_CHANNELS;
    }
    sound_exit();

#ifdef XBOX
    DMAbuf8 = (char *)malloc(SB_BUFFER_SIZE << 1 ) ;
    DMAbuf16 = (void *)DMAbuf8;
#endif

    // Allocate the maximum amount ever possibly needed for mixing
    if((mixbuf = malloc(MIXBUF_SIZE)) == NULL)
    {

#ifdef PSP
        SB_exit();
#endif
        return 0;
    }

    max_channels = channels;
    for(i = 0; i < max_channels; i++)
    {
        memset(&vchannel[i], 0, sizeof(channelstruct));
    }

    mixing_active = 0;
    mixing_inited = 1;
    List_Init(&samplelist);

    return 1;
}

// Returns time passed in milliseconds (since last call or start of playback),
// or 0xFFFFFFFF if not available. This function is useful when synchronizing
// stuff to sound.
u32 sound_getinterval()
{
    u32 msecs;

    if(!mixing_active)
    {
        return 0xFFFFFFFF;
    }

    msecs = 1000 * samplesplayed / playfrequency;
    samplesplayed -= msecs * playfrequency / 1000;

    return msecs;
}

