/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: blaster.h
 * Description: State shared by the C and asm halves of the MD/SideBlaster
 * DMA sound emulator, and the API it publishes in the cookie jar.
 *
 * The .S files are run through cpp and take their offsets from the
 * defines below. Each define is checked against the C struct it
 * describes, so the two cannot drift apart unnoticed.
 */

#ifndef BLASTER_H
#define BLASTER_H

/* 'SBLA': the API cookie and every XBRA id this program installs. */
#define BLASTER_ID 0x53424C41

/* The emulated register window. Hatari's STE decodes up to $FF893F,
 * but nothing at $FF8926 and above does anything on an STE. */
#define DMA_FIRST 0xFF8900
#define DMA_LAST 0xFF8925

/* struct replay_state, which the Timer D ISR reads every tick. */
#define REPLAY_POS 0
#define REPLAY_CUREND 4
#define REPLAY_TAPENDING 8
#define REPLAY_TABUSY 9

/* struct blaster_stats fields the asm bumps. */
#define STATS_TAFIRED 24

#ifndef __ASSEMBLER__

#include <stddef.h>
#include <stdint.h>

/* A compile-time check that works in gcc 4.6's C and the host's alike.
 * The builtin offsetof, because libcmini's is not a constant expression
 * as far as gcc 4.6 is concerned. */
#define BLASTER_ASSERT(cond, name) \
  typedef char blaster_assert_##name[(cond) ? 1 : -1]
#define BLASTER_OFFSETOF(type, field) __builtin_offsetof(type, field)

/* What the replay ISR needs, and nothing else, so it stays in one place
 * the asm can reach with small offsets. */
struct replay_state {
  volatile uint32_t pos;      /* next byte to play, as an ST address */
  volatile uint32_t curEnd;   /* end of the frame being played */
  volatile uint8_t taPending; /* a Timer A event is waiting to fire */
  volatile uint8_t taBusy;    /* inside a Timer A handler we called */
};

BLASTER_ASSERT(BLASTER_OFFSETOF(struct replay_state, pos) == REPLAY_POS, pos);
BLASTER_ASSERT(BLASTER_OFFSETOF(struct replay_state, curEnd) == REPLAY_CUREND,
               curEnd);
BLASTER_ASSERT(BLASTER_OFFSETOF(struct replay_state, taPending) == REPLAY_TAPENDING,
               taPending);
BLASTER_ASSERT(BLASTER_OFFSETOF(struct replay_state, taBusy) == REPLAY_TABUSY,
               taBusy);

/* Counters for tests and the debugger. Read-only to anyone else. */
struct blaster_stats {
  uint32_t handled;     /* faults emulated */
  uint32_t chained;     /* faults outside the window, passed on */
  uint32_t unsupported; /* faults in the window we could not decode */
  uint32_t frameEnds;   /* emulated end-of-frame events */
  uint32_t taEvents;    /* Timer A events counted */
  uint32_t taDropped;   /* Timer A events dropped: IERA bit clear */
  uint32_t taFired;     /* Timer A handler calls made */
  uint16_t lastMw;      /* last Microwire data word written */
  uint16_t mwCount;     /* Microwire commands sent to the backend */
};

BLASTER_ASSERT(BLASTER_OFFSETOF(struct blaster_stats, taFired) == STATS_TAFIRED,
               taFired);

/* Faults in the window that the decoder gave up on, newest last. */
#define BLASTER_LOG_SIZE 16

struct blaster_logent {
  uint32_t pc;   /* stacked PC */
  uint32_t addr; /* access address */
  uint16_t ir;   /* stacked IR */
  uint16_t ssw;  /* special status word, bits 4-0 */
};

struct blaster_log {
  uint16_t count; /* entries ever written; next slot is count % SIZE */
  uint16_t pad;
  struct blaster_logent ent[BLASTER_LOG_SIZE];
};

/* The 'SBLA' cookie points at this. A program uses it through adlib.h,
 * which finds the cookie and names each call for what it replaces on a
 * PC. Arguments are longs, on the stack (gcc's default ABI): adlib.h
 * widens them, so a caller built with -mshort need not.
 *
 * Two programs publish it. This one, the DMA emulator, is version 1. The
 * Multi-device's resident (target/atarist/src/userfw.s, res_api), which
 * plays an OPL3 through the DMA of an STE, Mega STE, TT or Falcon, and
 * through the YM on any ST, is version 5, and lays it out by hand: keep
 * the two in step.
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
 *                       next frames, which is what paces the RP. Leaves
 *                       the DMA and the YM alone, on any machine. The
 *                       music is heard about 100 ms after the writes,
 *                       plus whatever the program's own buffer holds.
 *   BLASTER_OUT_AUTO    the DMA where there is one, and the notes where
 *                       there is not.
 * adlibOpen is adlibOpenAs(BLASTER_OUT_AUTO, 0). The YM belongs to the
 * OPL while it is open without DMA: a program's own YM sound clashes
 * with it, and a stream's interrupt can land between a select and a
 * write that the program makes below IPL 6 (TOS's own are at IPL 7).
 *
 * Using the OPL: adlibOpen, then adlibWrite as the music driver runs,
 * calling adlibDelay(us) as time passes between its ticks (a 560 Hz
 * driver: adlibDelay(1786) a tick), so the writes are played with the
 * spacing they were made with, about 120 ms later. A driver that keeps
 * no time can leave adlibDelay out: its writes are played a tick at a
 * time. adlibClose when done; a program that ends without closing is
 * closed for it. Detection works before adlibOpen: the timer registers
 * drive adlibStatus as an AdLib's do, and its low bits read 0, as an
 * OPL3's do. Every entry point only touches RAM, so all of them may be
 * called from user mode or from an interrupt. */
#define BLASTER_API_VERSION 1
#define BLASTER_BACKEND_SW 0  /* 68000 replay through the YM */
#define BLASTER_BACKEND_MD 1  /* the Multi-device */
#define BLASTER_FLAG_DMA 1    /* STE DMA sound is emulated */
#define BLASTER_FLAG_OPL2 2   /* adlibWrite reaches an OPL2 */
#define BLASTER_FLAG_OPL3 4   /* and it is an OPL3: registers $100-$1FF */
#define BLASTER_FLAG_YM 8     /* adlibOpenAs takes the YM outputs */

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

struct blaster_api {
  uint32_t magic; /* BLASTER_ID */
  uint16_t version;
  uint16_t backend;
  uint32_t flags;
  void (*adlibWrite)(long reg, long val);
  long (*adlibStatus)(void);
  struct blaster_stats *stats; /* the emulator's; NULL from the resident */
  struct blaster_log *log;
  /* version 2 */
  long (*adlibOpen)(void); /* 0: playing. Takes the DMA until closed */
  void (*adlibClose)(void);
  void (*adlibDelay)(long us); /* the writes after this, us later */
  /* version 3 */
  void (*adlibOut)(long port, long val); /* $388-$38B, as on a PC */
  long (*adlibIn)(long port);
  const struct blaster_levels *levels;
  /* version 4: the rate played at (the YM's notes: 200, a second), or
   * -1 when already open, -2 when that output is not here (DMA on an ST
   * without it) */
  long (*adlibOpenAs)(long out, long hz);
  /* version 5: BLASTER_OUT_MIX's next frames, signed bytes, into dst;
   * silence where the RP has not got that far, or for any other
   * output. Returns how many were the OPL's. In supervisor mode on a
   * Mega STE, where it turns the cache off around the read. */
  long (*adlibRead)(void *dst, long frames);
};

/* userfw.s lays both out by hand (API_*, res_levels), and the RP writes
 * the record (sblevel_record): these are its numbers. The API's hold for
 * the ST's 32-bit pointers only. */
#ifdef __m68k__
BLASTER_ASSERT(BLASTER_OFFSETOF(struct blaster_api, adlibOpen) == 28, api_open);
BLASTER_ASSERT(BLASTER_OFFSETOF(struct blaster_api, adlibOut) == 40, api_out);
BLASTER_ASSERT(BLASTER_OFFSETOF(struct blaster_api, levels) == 48, api_levels);
BLASTER_ASSERT(BLASTER_OFFSETOF(struct blaster_api, adlibOpenAs) == 52,
               api_openas);
BLASTER_ASSERT(BLASTER_OFFSETOF(struct blaster_api, adlibRead) == 56,
               api_read);
#endif
BLASTER_ASSERT(BLASTER_OFFSETOF(struct blaster_levels, chan) == 8, lv_chan);
BLASTER_ASSERT(sizeof(struct blaster_levels) == 34, lv_size);

extern struct replay_state replay;
extern struct blaster_stats blaster_stats;
extern struct blaster_log blaster_log;

/* The MFP, through a pointer the host tests can aim at an array. */
extern volatile uint8_t *const blaster_mfp;

#define MFP_AER 0x03
#define MFP_IERA 0x07
#define MFP_IERB 0x09
#define MFP_IPRB 0x0D
#define MFP_ISRB 0x11
#define MFP_IMRA 0x13
#define MFP_IMRB 0x15
#define MFP_TACR 0x19
#define MFP_TCDCR 0x1D
#define MFP_TADR 0x1F
#define MFP_TDDR 0x25

/* Raise the IPL to 7 around state the Timer D ISR also touches. */
#ifdef __m68k__
static inline uint16_t blaster_ipl7(void) {
  uint16_t sr;
  __asm__ volatile("move.w %%sr,%0\n\tor.w #0x0700,%%sr"
                   : "=d"(sr)
                   :
                   : "cc");
  return sr;
}

static inline void blaster_iplRestore(uint16_t sr) {
  __asm__ volatile("move.w %0,%%sr" : : "d"(sr) : "cc");
}
#else
static inline uint16_t blaster_ipl7(void) { return 0; }
static inline void blaster_iplRestore(uint16_t sr) { (void)sr; }
#endif

#endif /* __ASSEMBLER__ */

#endif /* BLASTER_H */
