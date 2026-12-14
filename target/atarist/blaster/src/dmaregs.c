/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: dmaregs.c
 * Description: The STE DMA sound registers, modelled in memory.
 *
 * Behaviour follows Hatari's STE, which is the reference the test app
 * is compared against:
 *
 *   - Frame start and end are plain registers. They reach the replay
 *     only when playback starts and at each looped frame end, which is
 *     the STE's latching: a new frame written during playback takes
 *     effect at the next loop.
 *   - The counter reads as the play position while playing and as the
 *     frame start while stopped.
 *   - The bytes between registers read as $FF, the high bytes of the
 *     control and mode words as 0, and writes to them go nowhere.
 *   - Starting with start == end and loop off stops at once. With loop
 *     on, or with end below start, the frame never ends.
 *   - Timer A in event count mode counts the edges of "DMA sound
 *     active": falling (frame end, or a stop) with AER bit 4 clear,
 *     rising (playback start, or a loop) with it set.
 *   - Microwire: writing data starts a 16-step transfer in which data
 *     shifts out and the mask rotates back to where it started. A real
 *     transfer takes 16us; here it advances one step per read of either
 *     register, which is what the waiting loops do. A new write finishes
 *     a transfer still in progress instead of being dropped, because a
 *     program that waits with a delay loop never reads at all.
 */

#include "dmaregs.h"

#include "backend.h"
#include "blaster_emu.h"

#define CTRL_PLAY 0x01
#define CTRL_LOOP 0x02
#define MODE_MASK 0x8F
#define AER_TAI 0x10
#define TIMER_A 0x20
#define TACR_EVENT 0x08

struct replay_state replay;
struct blaster_stats blaster_stats;
struct blaster_log blaster_log;

static volatile uint8_t ctrl;
static uint8_t mode;
static uint32_t start;
static uint32_t end;

static uint16_t mwData;
static uint16_t mwMask;
static uint8_t mwSteps; /* transfer steps left */

static uint8_t taArmed;  /* TACR was 8 at the last event */
static uint8_t taLoaded; /* TADR as it read then */
static uint16_t taCount; /* events left before the next interrupt */

void dmaregs_reset(void) {
  ctrl = 0;
  mode = 0;
  start = 0;
  end = 0;
  mwData = 0;
  mwMask = 0;
  mwSteps = 0;
  taArmed = 0;
  taLoaded = 0;
  taCount = 0;
  replay.pos = 0;
  replay.curEnd = 0;
  replay.taPending = 0;
  replay.taBusy = 0;
}

/* The frame end as the replay sees it: one it can never reach when the
 * frame is empty or backwards, as on the STE. */
static uint32_t frameLimit(void) { return end > start ? end : 0xFFFFFFFF; }

/* One edge on Timer A's input. */
static void taEvent(void) {
  uint8_t tadr;

  if ((blaster_mfp[MFP_TACR] & 0x0F) != TACR_EVENT) {
    taArmed = 0;
    return;
  }

  /* Nothing drives TAI on a plain ST, so TADR reads back what was loaded
   * into it. A different value means the program set it again. */
  tadr = blaster_mfp[MFP_TADR];
  if (!taArmed || tadr != taLoaded) {
    taArmed = 1;
    taLoaded = tadr;
    taCount = tadr ? tadr : 256;
  }

  blaster_stats.taEvents++;
  if (--taCount) return;
  taCount = taLoaded ? taLoaded : 256;

  if (!(blaster_mfp[MFP_IERA] & TIMER_A)) {
    blaster_stats.taDropped++;
    return;
  }
  replay.taPending = 1;
}

void dmaregs_frameEnd(void) {
  blaster_stats.frameEnds++;
  if (ctrl & CTRL_LOOP) {
    replay.pos = start;
    replay.curEnd = frameLimit();
    taEvent(); /* falling then rising: one edge either way */
  } else {
    ctrl &= (uint8_t)~CTRL_PLAY;
    backend_stop();
    if (!(blaster_mfp[MFP_AER] & AER_TAI)) taEvent();
  }
}

static void writeCtrl(uint8_t v) {
  uint16_t sr = blaster_ipl7();
  uint8_t old = ctrl;

  ctrl = v & (CTRL_PLAY | CTRL_LOOP);
  if (!(old & CTRL_PLAY) && (ctrl & CTRL_PLAY)) {
    if (start == end && !(ctrl & CTRL_LOOP)) {
      ctrl &= (uint8_t)~CTRL_PLAY;
    } else {
      replay.pos = start;
      replay.curEnd = frameLimit();
      backend_start();
      if (blaster_mfp[MFP_AER] & AER_TAI) taEvent();
    }
  } else if ((old & CTRL_PLAY) && !(ctrl & CTRL_PLAY)) {
    backend_stop();
    if (!(blaster_mfp[MFP_AER] & AER_TAI)) taEvent();
  }
  blaster_iplRestore(sr);
}

static void writeMode(uint8_t v) {
  uint16_t sr = blaster_ipl7();

  mode = v & MODE_MASK;
  backend_setMode(mode);
  blaster_iplRestore(sr);
}

static uint16_t rotl16(uint16_t v, unsigned n) {
  n &= 15;
  return n ? (uint16_t)((v << n) | (v >> (16 - n))) : v;
}

static uint16_t mwRead(int isMask) {
  if (mwSteps) mwSteps--;
  if (isMask) return mwSteps ? rotl16(mwMask, 16 - mwSteps) : mwMask;
  return mwSteps ? (uint16_t)(mwData << (16 - mwSteps)) : 0;
}

/* Send the command the mask selects out of the data, as an LMC1992
 * would see it: the first run of mask bits that is at least 11 long and
 * starts with address %10 (the same scan Hatari does). */
static void mwSend(void) {
  int i;

  for (i = 15; i >= 0; i--) {
    uint16_t cmd = 0;
    unsigned len = 0;

    if (!(mwMask & (1u << i))) continue;
    while (i >= 0 && (mwMask & (1u << i))) {
      cmd = (uint16_t)((cmd << 1) | ((mwData >> i) & 1));
      len++;
      i--;
    }
    if (len >= 11 && ((cmd >> (len - 2)) & 3) == 2) {
      blaster_stats.mwCount++;
      backend_microwire(cmd & 0x1FF);
      return;
    }
  }
}

static void mwWrite(int isMask, uint16_t v) {
  mwSteps = 0;
  if (isMask) {
    mwMask = v;
    return;
  }
  mwData = v;
  mwSteps = 16;
  blaster_stats.lastMw = v;
  mwSend();
}

static uint8_t readByte(uint32_t off, uint32_t counter) {
  switch (off) {
    case 0x01:
      return ctrl;
    case 0x03:
      return (uint8_t)(start >> 16);
    case 0x05:
      return (uint8_t)(start >> 8);
    case 0x07:
      return (uint8_t)start;
    case 0x09:
      return (uint8_t)(counter >> 16);
    case 0x0B:
      return (uint8_t)(counter >> 8);
    case 0x0D:
      return (uint8_t)counter;
    case 0x0F:
      return (uint8_t)(end >> 16);
    case 0x11:
      return (uint8_t)(end >> 8);
    case 0x13:
      return (uint8_t)end;
    case 0x21:
      return mode;
    case 0x00: /* the control register's high byte */
    case 0x20: /* the mode register's */
      return 0;
    default:
      return 0xFF; /* no register: reads $FF, without a bus error */
  }
}

static void writeByte(uint32_t off, uint8_t v) {
  switch (off) {
    case 0x01:
      writeCtrl(v);
      break;
    /* DMA addresses stop at $3FFFFF on a 4 MB machine, and are even */
    case 0x03:
      start = (start & 0x00FFFF) | ((uint32_t)(v & 0x3F) << 16);
      break;
    case 0x05:
      start = (start & 0xFF00FF) | ((uint32_t)v << 8);
      break;
    case 0x07:
      start = (start & 0xFFFF00) | (v & 0xFE);
      break;
    case 0x0F:
      end = (end & 0x00FFFF) | ((uint32_t)(v & 0x3F) << 16);
      break;
    case 0x11:
      end = (end & 0xFF00FF) | ((uint32_t)v << 8);
      break;
    case 0x13:
      end = (end & 0xFFFF00) | (v & 0xFE);
      break;
    case 0x21:
      writeMode(v);
      break;
    default:
      break; /* the counter is read-only; the rest is void */
  }
}

uint32_t dmaregs_read(uint32_t addr, unsigned size) {
  uint32_t off = (addr & 0xFFFFFF) - DMA_FIRST;
  uint32_t counter = 0, v = 0;

  /* once per access, so its bytes agree with each other */
  if (off <= 0x0D && off + size > 0x08)
    counter = (ctrl & CTRL_PLAY) ? replay.pos & 0xFFFFFF : start;

  while (size) {
    if (off >= 0x22) {
      /* Microwire registers are words */
      uint16_t w = mwRead(off >= 0x24);
      if (size == 1) return (off & 1) ? (w & 0xFF) : (uint32_t)(w >> 8);
      v = (v << 16) | w;
      off += 2;
      size -= 2;
    } else {
      v = (v << 8) | readByte(off, counter);
      off++;
      size--;
    }
  }
  return v;
}

void dmaregs_write(uint32_t addr, unsigned size, uint32_t val) {
  uint32_t off = (addr & 0xFFFFFF) - DMA_FIRST;

  while (size) {
    if (off >= 0x22) {
      int isMask = off >= 0x24;
      if (size == 1) {
        uint16_t cur = isMask ? mwMask : mwData;
        uint16_t b = (uint16_t)(val & 0xFF);
        mwWrite(isMask, (off & 1) ? (uint16_t)((cur & 0xFF00) | b)
                                  : (uint16_t)((cur & 0x00FF) | (b << 8)));
        return;
      }
      mwWrite(isMask, (uint16_t)(val >> ((size - 2) * 8)));
      off += 2;
      size -= 2;
    } else {
      writeByte(off, (uint8_t)(val >> ((size - 1) * 8)));
      off++;
      size--;
    }
  }
}
