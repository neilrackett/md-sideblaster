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
 * File: blaster.h
 * Description: The SBLA cookie: MD/SideBlaster's API, as a program finds
 * it in the cookie jar. Most programs use it through adlib.h, which
 * finds the cookie and names each call for what it replaces on a PC.
 *
 * This header and adlib.h are the developer's half, under the BSD
 * 2-clause licence above, so a program of any licence can include them.
 * What they call (the Multi-device's firmware) is GPL-3.0-or-later.
 */

#ifndef BLASTER_H
#define BLASTER_H

/* 'SBLA': the cookie, and the XBRA id of what installs it. */
#define BLASTER_ID 0x53424C41

#ifndef __ASSEMBLER__

#include <stddef.h>
#include <stdint.h>

/* A compile-time check that works in gcc 4.6's C and the host's alike.
 * The builtin offsetof, because libcmini's is not a constant expression
 * as far as gcc 4.6 is concerned. */
#define BLASTER_ASSERT(cond, name) \
  typedef char blaster_assert_##name[(cond) ? 1 : -1]
#define BLASTER_OFFSETOF(type, field) __builtin_offsetof(type, field)

/* The 'SBLA' cookie points at this. Arguments are longs, on the stack
 * (gcc's default ABI): adlib.h widens them, so a caller built with
 * -mshort need not.
 *
 * Two programs publish it. MD/SideBlaster's DMA sound emulator for a
 * plain ST, BLASTER.PRG, is version 1, and has no OPL. The Multi-device's
 * resident (md-sideblaster's target/atarist/src/userfw.s, res_api), which
 * plays an OPL3 through the DMA of an STE, Mega STE, TT or Falcon,
 * through the YM on any ST, or into a program's own mixer, is version
 * BLASTER_VERSION_OPL with BLASTER_FLAG_OPL2, and lays it out by hand:
 * keep the two in step.
 *
 * Where it is heard (adlibOpenAs), the program's choice:
 *   BLASTER_OUT_DMA     the RP's OPL3 in stereo through the DMA, at
 *                       6,258, 12,517 or 25,033 Hz, the nearest to hz
 *                       (0 is 25,033; a Falcon, which has no 6,258,
 *                       gets 12,517). Takes the DMA until closed.
 *   BLASTER_OUT_YM      the OPL's notes on the YM's three square waves:
 *                       the RP follows the chip's envelopes and pitches,
 *                       and the ST writes 11 YM registers a hook tick.
 *                       About 1.5% of an 8 MHz ST; sounds like a chip
 *                       tune of the music, drums as noise, and its notes
 *                       land to the hook's 20 ms.
 *   BLASTER_OUT_STREAM  the RP's OPL3 as mono samples, played through
 *                       the YM's three volumes from Timer A at hz
 *                       (2,410-19,820, Timer A's nearest; 0 is 8 kHz).
 *                       The FM sound, at about 280 cycles a sample on an
 *                       8 MHz ST: 22% of it at 6 kHz, 28% at 8, 35% at
 *                       10, 44% at 12.5. Takes Timer A until closed, not
 *                       Timer D, so the serial port (and COMpad) keep
 *                       working.
 *   BLASTER_OUT_MIX     the RP's OPL3 as mono samples at hz (2,410-
 *                       25,033; 0 is 12,517), for a program to mix with
 *                       its own sound and play however it plays that:
 *                       its mixer calls adlibRead(dst, frames) for the
 *                       next frames, and has to keep calling it, muted
 *                       or not, for the music to carry on. Leaves the
 *                       DMA and the YM alone, on any machine. The music
 *                       is heard about 140 ms after the writes, as with
 *                       the DMA, plus whatever the program's own buffer
 *                       holds.
 *   BLASTER_OUT_AUTO    the DMA where there is one, and the notes where
 *                       there is not.
 * The YM belongs to the OPL while it plays there: a program's own YM
 * sound clashes with it, and a stream's interrupt can land between a
 * select and a write that the program makes below IPL 6 (TOS's own are
 * at IPL 7).
 *
 * Using the OPL: adlibOpenAs, then adlibWrite as the music driver runs,
 * calling adlibDelay(us) as time passes between its ticks (a 560 Hz
 * driver: adlibDelay(1786) a tick), so the writes are played with the
 * spacing they were made with, about 140 ms later. A driver that keeps
 * no time can leave adlibDelay out: its writes are played a tick at a
 * time. adlibOpenAs again, while open, moves the music to another
 * output without stopping it (a game that starts its own mixer: from
 * the DMA into the mix). adlibClose when done; a program that ends
 * without closing is closed for it. Detection works before adlibOpenAs:
 * the timer registers drive adlibStatus as an AdLib's do, and its low
 * bits read 0, as an OPL3's do. Every entry point only touches RAM, so
 * all of them may be called from user mode or from an interrupt.
 *
 * MIDI (version BLASTER_VERSION_MIDI, BLASTER_FLAG_MIDI): midiWrite(byte)
 * sends one byte of MIDI, as a PC program sends it to a Sound Blaster's
 * MPU-401 in UART mode, to a General MIDI player on the RP that plays it
 * on the same OPL3: Chocolate Doom's, with Freedoom's GENMIDI bank, 18
 * voices, drums on channel 10. It is timed by adlibDelay, as adlibWrite
 * is, and heard through whichever output adlibOpenAs chose, only while
 * open. Running status is understood; real-time bytes are ignored and
 * SysEx is skipped. The player uses every channel of the chip, so a
 * program plays MIDI or writes the OPL, not both. A new session (an
 * adlibOpenAs while closed) starts it with every note off. */
#define BLASTER_VERSION_OPL 2 /* the resident's: the OPL, these calls */
#define BLASTER_VERSION_MIDI 3 /* and midiWrite */
#define BLASTER_BACKEND_SW 0  /* 68000 replay through the YM */
#define BLASTER_BACKEND_MD 1  /* the Multi-device */
#define BLASTER_FLAG_DMA 1    /* STE DMA sound is emulated */
#define BLASTER_FLAG_OPL2 2   /* adlibWrite reaches an OPL2 */
#define BLASTER_FLAG_OPL3 4   /* and it is an OPL3: registers $100-$1FF */
#define BLASTER_FLAG_YM 8     /* adlibOpenAs takes the YM outputs */
#define BLASTER_FLAG_MIDI 16  /* midiWrite plays General MIDI on the OPL3 */

#define BLASTER_OUT_AUTO 0
#define BLASTER_OUT_DMA 1
#define BLASTER_OUT_YM 2
#define BLASTER_OUT_STREAM 3
#define BLASTER_OUT_MIX 4

/* What is being heard now, for a visualiser, updated 50 times a second
 * while the device is open. Levels are 0-255 in 3/8 dB steps (16 to a
 * doubling); beat is how far the bass has just jumped above its recent
 * average; chan is each OPL channel's envelope, 0 silent to 255 full.
 * Read seq, then what you want, then seq again: if it moved, read
 * again. */
struct blaster_levels {
  uint16_t seq;
  uint8_t level;    /* the whole mix */
  uint8_t beat;
  uint8_t band[4];  /* bass, low mid, high mid, treble */
  uint8_t chan[18]; /* channels 0-8, then the OPL3's 9-17 */
  uint8_t reserved[8];
};

struct blaster_stats; /* the emulator's own, in blaster_emu.h */
struct blaster_log;

struct blaster_api {
  uint32_t magic; /* BLASTER_ID */
  uint16_t version;
  uint16_t backend;
  uint32_t flags;
  void (*adlibWrite)(long reg, long val); /* $000-$1FF */
  long (*adlibStatus)(void);
  struct blaster_stats *stats; /* the emulator's; NULL from the resident */
  struct blaster_log *log;
  /* The rest are the OPL's, NULL from the emulator. adlibOpenAs: the
   * rate played at (the YM's notes: 200, a second), or -2 when that
   * output is not here (DMA on an ST without it). */
  long (*adlibOpenAs)(long out, long hz);
  void (*adlibClose)(void);
  void (*adlibDelay)(long us); /* the writes after this, us later */
  /* BLASTER_OUT_MIX's next frames, signed bytes, into dst; silence for
   * what is not there yet, or for any other output. Returns how many
   * were the OPL's. */
  long (*adlibRead)(void *dst, long frames);
  const struct blaster_levels *levels;
  void (*midiWrite)(long byte); /* BLASTER_FLAG_MIDI's: one byte of MIDI */
};

/* userfw.s lays both out by hand (API_*, res_levels), and the RP writes
 * the record (sblevel_record): these are its numbers. The API's hold for
 * the ST's 32-bit pointers only. */
#ifdef __m68k__
BLASTER_ASSERT(BLASTER_OFFSETOF(struct blaster_api, adlibOpenAs) == 28,
               api_openas);
BLASTER_ASSERT(BLASTER_OFFSETOF(struct blaster_api, adlibRead) == 40,
               api_read);
BLASTER_ASSERT(BLASTER_OFFSETOF(struct blaster_api, levels) == 44, api_levels);
BLASTER_ASSERT(BLASTER_OFFSETOF(struct blaster_api, midiWrite) == 48,
               api_midi);
#endif
BLASTER_ASSERT(BLASTER_OFFSETOF(struct blaster_levels, chan) == 8, lv_chan);
BLASTER_ASSERT(sizeof(struct blaster_levels) == 34, lv_size);

#endif /* __ASSEMBLER__ */

#endif /* BLASTER_H */
