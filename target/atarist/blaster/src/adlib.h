/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: adlib.h
 * Description: MD/SideBlaster's OPL3 for a program ported from a PC with
 * an AdLib or a Sound Blaster: the SBLA cookie (blaster.h) behind
 * functions named for what they replace.
 *
 * Porting a PC music driver:
 *
 *  1. In one source file, #define ADLIB_IMPLEMENTATION before including
 *     this header. Include it plainly everywhere else.
 *
 *  2. Call adlib_init() once at start: 0 means there is no OPL. It reads
 *     the cookie jar, so not from an interrupt. Then adlib_open() before
 *     playing, and adlib_close() when done.
 *
 *  3. Most engines write the chip through one function of their own
 *     (id's alOut, Chocolate Doom's OPL_WriteRegister). Make it call
 *     adlib_write(reg, val): registers $000-$0FF are the first bank,
 *     $100-$1FF the OPL3's second. Code that does its own port I/O can
 *     call adlib_outb and adlib_inb with the PC's port numbers, $388-$38B
 *     or a Sound Blaster's $220-$22B (only the low two bits count), so
 *     one of these switches it across:
 *
 *         #define outp(port, val) adlib_outb(port, val)      Watcom, MSC
 *         #define inp(port) adlib_inb(port)
 *         #define outportb(port, val) adlib_outb(port, val)  Borland
 *         #define inportb(port) adlib_inb(port)
 *
 *     Leave out the delay loops after each write: writes are queued, so
 *     those only waste the ST's time.
 *
 *  4. The one thing a PC driver never did: say how time passes, with
 *     adlib_delay_us(us), as the driver's ticks go by (a 560 Hz driver:
 *     adlib_delay_us(1786) a tick). The writes are then played exactly
 *     that far apart, about 120 ms later. A driver that keeps no time
 *     still plays, its writes grouped to the resident's 20 ms ticks.
 *
 *  5. Where the program has a mixer of its own (an STE game's sound
 *     effects), open the OPL with adlib_open_as(ADLIB_OUT_MIX, rate) at
 *     the mixer's rate and have the mixer add adlib_read(buf, frames)'s
 *     bytes in as one more voice. The music then shares the program's
 *     output, at its rate, rather than taking the DMA from it.
 *
 * AdLib detection works as on a PC. Every function but adlib_init only
 * touches RAM, so it may be called from user mode or an interrupt;
 * adlib_read also reads the cartridge, and wants supervisor mode on a
 * Mega STE.
 * Arguments are widened here, so a program built with -mshort can call
 * these as they are. blaster.h has the rest: the outputs, the levels.
 */

#ifndef ADLIB_H
#define ADLIB_H

#include <stdint.h>

#include "blaster.h"

/* Where the OPL is heard (adlib_open_as; blaster.h has more on each). */
#define ADLIB_OUT_AUTO BLASTER_OUT_AUTO     /* the DMA if any, else notes */
#define ADLIB_OUT_DMA BLASTER_OUT_DMA       /* the OPL3, stereo, DMA rates */
#define ADLIB_OUT_YM BLASTER_OUT_YM         /* the YM: its notes, near free */
#define ADLIB_OUT_STREAM BLASTER_OUT_STREAM /* the YM: samples, at hz */
#define ADLIB_OUT_MIX BLASTER_OUT_MIX       /* mono, for the program's mixer */

/* The cookie's table, or 0 before adlib_init or where there is no OPL. */
extern const struct blaster_api *adlib_api;

/* 1 when there is an OPL (and adlib_api is set), 0 when not. */
int adlib_init(void);

/* 0: playing. Not 0: already open. */
static inline long adlib_open(void) { return adlib_api->adlibOpen(); }

/* The rate played at (notes: 200 sets a second), -1 already open, -2
 * that output is not here. */
static inline long adlib_open_as(int out, long hz) {
  return adlib_api->adlibOpenAs(out, hz);
}

/* ADLIB_OUT_MIX: the next frames, signed bytes, into dst. How many were
 * the OPL's; the rest are silence. */
static inline long adlib_read(void *dst, long frames) {
  return adlib_api->adlibRead(dst, frames);
}

static inline void adlib_close(void) { adlib_api->adlibClose(); }

static inline void adlib_write(int reg, int val) {
  adlib_api->adlibWrite((long)reg, (long)val);
}

static inline void adlib_outb(int port, int val) {
  adlib_api->adlibOut((long)port, (long)val);
}

static inline int adlib_inb(int port) {
  return (int)adlib_api->adlibIn((long)port);
}

static inline int adlib_status(void) { return (int)adlib_api->adlibStatus(); }

static inline void adlib_delay_us(long us) { adlib_api->adlibDelay(us); }

/* What is being heard now, for a visualiser (blaster.h). */
static inline const struct blaster_levels *adlib_levels(void) {
  return adlib_api->levels;
}

#ifdef ADLIB_IMPLEMENTATION
#include <mint/osbind.h>

const struct blaster_api *adlib_api;

/* The first SBLA with an OPL: the DMA emulator, BLASTER.PRG, publishes
 * one without (version 1). In supervisor mode, for the jar. */
static long adlibFind(void) {
  const uint32_t *c = *(const uint32_t *volatile *)0x5A0;

  for (; c && c[0]; c += 2) {
    const struct blaster_api *a = (const struct blaster_api *)c[1];
    if (c[0] == BLASTER_ID && a->version >= 5 &&
        (a->flags & BLASTER_FLAG_OPL2)) {
      adlib_api = a;
      break;
    }
  }
  return 0;
}

int adlib_init(void) {
  adlib_api = 0;
  (void)Supexec(adlibFind);
  return adlib_api != 0;
}
#endif /* ADLIB_IMPLEMENTATION */

#endif /* ADLIB_H */
