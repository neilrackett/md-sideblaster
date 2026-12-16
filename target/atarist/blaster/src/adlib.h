/*
 * Copyright (c) 2026, Neil Rackett
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS
 * IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
 * TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
 * PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED
 * TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
 * LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
 * NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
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
 *     playing (the DMA where there is one, the YM where not; or
 *     adlib_open_as to choose), and adlib_close() when done.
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
 *     adlib_delay_us(1786) a tick, whether it wrote anything or not).
 *     The writes are then played exactly that far apart, about 140 ms
 *     later. A driver that keeps no time still plays, its writes
 *     grouped to the resident's 20 ms ticks.
 *
 *  5. Where the program has a mixer of its own (an STE game's sound
 *     effects), open the OPL with adlib_open_as(ADLIB_OUT_MIX, rate) at
 *     the mixer's rate and have the mixer add adlib_read(buf, frames)'s
 *     signed bytes in as one more voice, every time it mixes, even
 *     while the music is muted: the reads are what keep it going. The
 *     music then shares the program's output, at its rate, rather than
 *     taking the DMA from it. adlib_open_as while open moves the music
 *     without a break, so a program can start on the DMA and move into
 *     its mixer once that is running.
 *
 *  6. General MIDI, where a PC game sends it to a Sound Blaster's
 *     MPU-401: if adlib_has_midi(), open as above, then midi_write(b)
 *     each byte its driver would have sent the MPU's data port, with
 *     adlib_delay_us between them as time passes (step 4). The RP plays
 *     it on the OPL3 as a Sound Blaster's FM chip would (blaster.h). A
 *     driver that does its own port I/O in UART mode can call
 *     mpu401_outb and mpu401_inb with $330 and $331 instead: they
 *     acknowledge the reset and UART commands and are always ready, so
 *     detection passes. Beside an AdLib's ports, for instance:
 *
 *         #define outp(port, val) ((((port) & ~1) == 0x330) ? \
 *             mpu401_outb(port, val) : adlib_outb(port, val))
 *
 *     MIDI and the OPL share the chip: use one or the other.
 *
 * AdLib detection works as on a PC. Every function but adlib_init only
 * touches RAM, so it may be called from user mode or an interrupt.
 * Arguments are widened here, so a program built with -mshort can call
 * these as they are. blaster.h has the rest: the outputs, the levels.
 *
 * This header and blaster.h are under the BSD 2-clause licence above, so
 * a program of any licence can include them: copy both into it.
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

/* The rate played at (notes: 200 sets a second), or -2 when that output
 * is not here. While open, the music moves there and carries on. */
static inline long adlib_open_as(int out, long hz) {
  return adlib_api->adlibOpenAs(out, hz);
}

/* adlib_open_as(ADLIB_OUT_AUTO, 0): the DMA where there is one, at
 * 25,033 Hz, and the notes on the YM where not. */
static inline long adlib_open(void) {
  return adlib_open_as(ADLIB_OUT_AUTO, 0);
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

static inline int adlib_status(void) { return (int)adlib_api->adlibStatus(); }

/* A PC's ports: an even one ($388, or $38A for the OPL3's second bank)
 * selects a register, an odd one writes it; reading an even one is the
 * status. */
extern int adlib_latch;

static inline void adlib_outb(int port, int val) {
  if (port & 1)
    adlib_write(adlib_latch, val);
  else
    adlib_latch = ((port & 2) << 7) | (val & 0xFF);
}

static inline int adlib_inb(int port) {
  return port & 1 ? 0xFF : adlib_status();
}

static inline void adlib_delay_us(long us) { adlib_api->adlibDelay(us); }

/* What is being heard now, for a visualiser (blaster.h). */
static inline const struct blaster_levels *adlib_levels(void) {
  return adlib_api->levels;
}

/* 1 when midi_write plays (a resident with MIDI), 0 when not. */
static inline int adlib_has_midi(void) {
  return adlib_api && (adlib_api->flags & BLASTER_FLAG_MIDI) != 0;
}

/* One byte of MIDI, played on the OPL3 at the program's time, while open
 * (blaster.h). */
static inline void midi_write(int b) { adlib_api->midiWrite((long)(b & 0xFF)); }

/* An MPU-401 in UART mode: the odd port ($331) takes commands, each
 * acknowledged ($FE, read from the even port), and reads as the status
 * (bit 7 clear: a byte to read; bit 6 clear: ready to write); the even
 * port ($330) takes MIDI. */
extern int mpu401_ack;

static inline void mpu401_outb(int port, int val) {
  if (port & 1)
    mpu401_ack = 1;
  else
    midi_write(val);
}

static inline int mpu401_inb(int port) {
  if (port & 1) return mpu401_ack ? 0x3F : 0xBF;
  mpu401_ack = 0;
  return 0xFE;
}

#ifdef ADLIB_IMPLEMENTATION
#include <mint/osbind.h>

const struct blaster_api *adlib_api;
int adlib_latch;
int mpu401_ack;

/* The first SBLA with an OPL: the DMA emulator, BLASTER.PRG, publishes
 * one without (version 1). In supervisor mode, for the jar. */
static long adlibFind(void) {
  const uint32_t *c = *(const uint32_t *volatile *)0x5A0;

  for (; c && c[0]; c += 2) {
    const struct blaster_api *a = (const struct blaster_api *)c[1];
    if (c[0] == BLASTER_ID && a->version >= BLASTER_VERSION_OPL &&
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
