/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: backend_sw.c
 * Description: Software backend: replay through the YM from Timer D.
 *
 * While playback runs this owns Timer D, which TOS uses as the serial
 * port's baud rate clock, and the YM's three channels. Both are given
 * back when it stops: Timer D at the baud rate TOS had, the YM with its
 * mixer and volumes as they were. Starting goes through the ramp in
 * replay.S, so the YM's volumes climb to the replay's silence over 10 ms
 * rather than jumping there with a click.
 *
 * Timer D at /4 with data 98 runs at 2457600 / 4 / 98 = 6269 Hz, 0.17%
 * above the STE's 6258 Hz. Faster rates are decimated by stepping 2, 4
 * or 8 frames per tick; stereo is averaged to mono. No filtering:
 * compatibility and CPU time come before quality.
 */

#include "backend.h"
#include "blaster_emu.h"
#include "ymtab.h"

#define YM_SELECT (*(volatile uint8_t *)0xFFFF8800)
#define YM_WRITE (*(volatile uint8_t *)0xFFFF8802)
#define VEC_TIMER_D (*(volatile uint32_t *)0x110)

#define TIMER_D 0x10
#define TIMER_D_PRESCALE_4 1
#define TIMER_D_DATA 98

/* replay.S */
extern void replay_isrMono(void);
extern void replay_isrStereo(void);
extern void replay_isrRamp(void);
extern uint32_t replay_oldMono;
extern uint32_t replay_oldStereo;
extern uint32_t replay_oldRamp;
extern char replay_stepMono[];
extern char replay_stepStereo[];

volatile uint8_t *const blaster_mfp = (volatile uint8_t *)0xFFFFFA00;

/* Three $0R00VV00 longs a level, and one spare to make it 16 bytes. */
uint32_t sw_ymtab[256][4];

/* The ramp's next sample, and the ISR it hands over to at 0. */
volatile uint8_t replay_rampSample;
uint32_t replay_rampTo;

static uint8_t playing;
static uint8_t stereo = 1;
static uint8_t serialTddr = 2; /* 9600 baud */
static uint8_t savedTimerD;    /* Timer D's control nibble */
static uint8_t savedYm[4];     /* mixer, then volumes A-C */
static uint8_t attenSteps;
static uint8_t master = 40, left = 20, right = 20;

static uint8_t ymRead(uint8_t reg) {
  YM_SELECT = reg;
  return YM_SELECT;
}

static void ymWrite(uint8_t reg, uint8_t v) {
  YM_SELECT = reg;
  YM_WRITE = v;
}

/* Index by the sample as stored: raw 0-127 is 0..127, 128-255 is
 * -128..-1. ymtab_levels runs from -128 up. */
static void buildTable(unsigned atten) {
  unsigned r, ch;

  for (r = 0; r < 256; r++) {
    const uint8_t *lv = ymtab_levels[r ^ 0x80];
    for (ch = 0; ch < 3; ch++) {
      int v = (int)lv[ch] - (int)atten;
      sw_ymtab[r][ch] = ((uint32_t)(8 + ch) << 24) | ((uint32_t)(v < 0 ? 0 : v) << 8);
    }
  }
}

static uint32_t isrFor(int st) {
  return st ? (uint32_t)replay_isrStereo : (uint32_t)replay_isrMono;
}

static int vectorIsReplay(void) {
  return VEC_TIMER_D == isrFor(0) || VEC_TIMER_D == isrFor(1);
}

static int vectorIsOurs(void) {
  return vectorIsReplay() || VEC_TIMER_D == (uint32_t)replay_isrRamp;
}

void backend_init(uint8_t tddr) {
  serialTddr = tddr;
  buildTable(0);
  backend_setMode(0);
}

void backend_start(void) {
  unsigned i;

  if (playing) return;

  for (i = 0; i < 4; i++) savedYm[i] = ymRead((uint8_t)(7 + i));
  /* tone and noise off on A-C, keeping the port direction bits */
  ymWrite(7, (uint8_t)((savedYm[0] & 0xC0) | 0x3F));

  savedTimerD = blaster_mfp[MFP_TCDCR] & 0x07;
  blaster_mfp[MFP_TCDCR] &= 0xF0;
  if (!vectorIsOurs()) {
    replay_oldMono = VEC_TIMER_D;
    replay_oldStereo = VEC_TIMER_D;
    replay_oldRamp = VEC_TIMER_D;
  }
  replay_rampSample = 0x80; /* -128 */
  VEC_TIMER_D = (uint32_t)replay_isrRamp;
  blaster_mfp[MFP_TDDR] = TIMER_D_DATA;
  blaster_mfp[MFP_TCDCR] =
      (uint8_t)((blaster_mfp[MFP_TCDCR] & 0xF0) | TIMER_D_PRESCALE_4);
  blaster_mfp[MFP_IERB] |= TIMER_D;
  blaster_mfp[MFP_IMRB] |= TIMER_D;
  playing = 1;
}

void backend_stop(void) {
  unsigned i;

  if (!playing) return;

  blaster_mfp[MFP_IERB] &= (uint8_t)~TIMER_D;
  blaster_mfp[MFP_IMRB] &= (uint8_t)~TIMER_D;
  blaster_mfp[MFP_IPRB] = (uint8_t)~TIMER_D;
  blaster_mfp[MFP_ISRB] = (uint8_t)~TIMER_D;
  blaster_mfp[MFP_TCDCR] &= 0xF0;
  blaster_mfp[MFP_TDDR] = serialTddr;
  blaster_mfp[MFP_TCDCR] =
      (uint8_t)((blaster_mfp[MFP_TCDCR] & 0xF0) | savedTimerD);
  if (vectorIsOurs()) VEC_TIMER_D = replay_oldMono;

  for (i = 0; i < 4; i++) ymWrite((uint8_t)(7 + i), savedYm[i]);
  playing = 0;
}

void backend_setMode(uint8_t mode) {
  int st = !(mode & 0x80);
  int16_t step = (int16_t)((1 << (mode & 3)) * (st ? 2 : 1));

  /* the displacement of the lea at each step label */
  *(volatile int16_t *)(replay_stepMono + 2) = step;
  *(volatile int16_t *)(replay_stepStereo + 2) = step;
  stereo = (uint8_t)st;
  replay_rampTo = isrFor(st);
  if (playing && vectorIsReplay()) VEC_TIMER_D = isrFor(st);
}

/* Master is 0-40 (-80 to 0 dB), left and right 0-20 (-40 to 0 dB), all
 * in 2 dB steps. A YM volume step is about 3 dB, so the attenuation is
 * applied by lowering every channel's volume in the table that many
 * steps. Bass, treble and mixing have nothing to act on here. */
void backend_microwire(uint16_t cmd) {
  unsigned v = cmd & 0x3F, db;

  switch ((cmd >> 6) & 7) {
    case 3:
      master = (uint8_t)(v > 40 ? 40 : v);
      break;
    case 4:
      right = (uint8_t)(v > 20 ? 20 : v);
      break;
    case 5:
      left = (uint8_t)(v > 20 ? 20 : v);
      break;
    default:
      return;
  }

  db = (40u - master) * 2 + (40u - left - right);
  v = (db + 1) / 3;
  if (v > 15) v = 15;
  if (v != attenSteps) {
    attenSteps = (uint8_t)v;
    buildTable(v);
  }
}
