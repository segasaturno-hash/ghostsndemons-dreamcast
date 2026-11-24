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
