/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: blaster_emu.h
 * Description: State shared by the C and asm halves of the MD/SideBlaster
 * DMA sound emulator, BLASTER.PRG. Its public API is blaster.h.
 *
 * The .S files are run through cpp and take their offsets from the
 * defines below. Each define is checked against the C struct it
 * describes, so the two cannot drift apart unnoticed.
 */

#ifndef BLASTER_EMU_H
#define BLASTER_EMU_H

#include "blaster.h"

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

/* The cookie's version from the emulator, which has no OPL. */
#define BLASTER_API_VERSION 1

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

#endif /* BLASTER_EMU_H */
