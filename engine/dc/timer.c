/*
 * OpenBOR - http://www.LavaLit.com
 * -----------------------------------------------------------------------
 * Licensed under the BSD license, see LICENSE in OpenBOR root for details.
 *
 * Copyright (c) 2004 - 2011 OpenBOR Team
 */

#include "kos.h"
#include "timer.h"

static unsigned lastinterval = 0;
static unsigned tickinit = 0;

unsigned getTicks()
{
	return ((unsigned) timer_ms_gettime64()) - tickinit;
}

void borTimerInit()
{
	tickinit = (unsigned) timer_ms_gettime64();
}

void borTimerExit() { }

unsigned timer_getinterval(unsigned freq)
{
	unsigned tickspassed,ebx,blocksize,now;
	now=timer_gettick();
	ebx=now-lastinterval;
	blocksize=1000/freq;
	ebx+=1000%freq;
	tickspassed=ebx/blocksize;
	ebx-=ebx%blocksize;
	lastinterval+=ebx;
	return tickspassed;
}

unsigned timer_gettick()
{
  	return getTicks();
}
