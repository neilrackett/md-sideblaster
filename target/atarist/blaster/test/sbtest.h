/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: sbtest.h
 * Description: What SBTEST.PRG and SBYM.PRG share: PASS and FAIL lines,
 * cookies, the levels watched while playing, and the notes and drums
 * they both play, timed with adlibDelay a VBL at a time, as
 * emu/sbtest.py and emu/sbymtest.py expect them. Functions are static
 * inline, so a program that leaves one out is not warned about it.
 */
#ifndef SBTEST_H
#define SBTEST_H

#include <mint/osbind.h>
#include <stdint.h>

#include "../../../../rp/src/include/sound.h"
#define ADLIB_IMPLEMENTATION /* each test is one file */
#include "../src/adlib.h"

/* the RP's sound header, as the ST sees it */
#define SB_HEADER ((volatile uint16_t *)(0xFA0000UL + SOUND_HEADER_OFFSET))

#define P_COOKIES (*(uint32_t *volatile *)0x5A0)

static int failures;

static inline void say(const char *s) { (void)Cconws(s); }

static inline void sayDec(long v) {
  char b[12];
  int i = 11;

  b[i] = 0;
  if (v < 0) {
    say("-");
    v = -v;
  }
  do {
    b[--i] = (char)('0' + v % 10);
    v /= 10;
  } while (v);
  say(b + i);
}

static inline void check(int ok, const char *what) {
  say(ok ? "PASS " : "FAIL ");
  say(what);
  say("\r\n");
  if (!ok) failures++;
}

/* ---- cookies ------------------------------------------------------- */

static uint32_t cookieId, cookieValue;

static inline long findCookie(void) {
  const uint32_t *c = P_COOKIES;

  for (; c && c[0]; c += 2)
    if (c[0] == cookieId) {
      cookieValue = c[1];
      break;
    }
  return 0;
}

/* A cookie's value, or 0 when there is none. */
static inline uint32_t cookie(uint32_t id) {
  cookieId = id;
  cookieValue = 0;
  (void)Supexec(findCookie);
  return cookieValue;
}

/* ---- the levels, watched while playing ----------------------------- */

static uint16_t lastSeq;
static int seqMoves, maxLevel, maxBeat, maxChan0, maxBass, maxTreble;

static inline void watch(void) {
  const struct blaster_levels *l = adlib_levels();
  uint16_t seq = l->seq;

  if (seq != lastSeq) {
    lastSeq = seq;
    seqMoves++;
  }
  if (l->level > maxLevel) maxLevel = l->level;
  if (l->beat > maxBeat) maxBeat = l->beat;
  if (l->chan[0] > maxChan0) maxChan0 = l->chan[0];
  if (l->band[0] > maxBass) maxBass = l->band[0];
  if (l->band[3] > maxTreble) maxTreble = l->band[3];
}

/* ---- playing ------------------------------------------------------- */

static inline void w(int reg, int val) { adlib_write(reg, val); }

/* n VBLs of music time: wait for each, and say it has passed. */
static inline void ticks(int n) {
  while (n-- > 0) {
    Vsync();
    adlib_delay_us(20000);
    watch();
  }
}

/* a plain sine on channel ch's carrier (bank b: 0 or 0x100) */
static inline void sine(int b, int ch) {
  static const uint8_t op[9] = {0, 1, 2, 8, 9, 10, 16, 17, 18};
  int m = op[ch], c = op[ch] + 3;

  w(b | (0x20 + m), 0x21);
  w(b | (0x20 + c), 0x21);
  w(b | (0x40 + m), 0x3F); /* the modulator silent */
  w(b | (0x40 + c), 0x06);
  w(b | (0x60 + m), 0xF0);
  w(b | (0x60 + c), 0xF0);
  w(b | (0x80 + m), 0x0F); /* full sustain, the fastest release: a */
  w(b | (0x80 + c), 0x0F); /* note ends where it is keyed off */
}

/* block << 10 | F-number: f = fnum * 49716 / 2^(20 - block) */
#define A4 ((4 << 10) | 580)
#define E5 ((4 << 10) | 869)

static inline void keyOn(int b, int ch, int note) {
  w(b | (0xA0 + ch), note & 0xFF);
  w(b | (0xB0 + ch), 0x20 | ((note >> 10) << 2) | ((note >> 8) & 3));
}

static inline void keyOff(int b, int ch, int note) {
  w(b | (0xB0 + ch), ((note >> 10) << 2) | ((note >> 8) & 3));
}

/* A bar of drums in rhythm mode: 52 ticks. */
static inline void drums(void) {
  int beat;

  /* the bass drum is channel 6, both operators; the hi-hat and snare
   * are channel 7's two */
  w(0x30, 0x00);
  w(0x33, 0x00);
  w(0x50, 0x0B);
  w(0x53, 0x00);
  w(0x70, 0xF8);
  w(0x73, 0xF6);
  w(0x90, 0x47);
  w(0x93, 0x46);
  w(0xC6, 0x08);
  w(0xA6, 0x57);
  w(0xB6, 0x05); /* block 1: a low thump */
  w(0x31, 0x01);
  w(0x34, 0x01);
  w(0x51, 0x00);
  w(0x54, 0x00);
  w(0x71, 0xF9);
  w(0x74, 0xF8);
  w(0x91, 0x08);
  w(0x94, 0x47);
  w(0xA7, 0x00);
  w(0xB7, 0x0A);
  w(0xA8, 0x00);
  w(0xB8, 0x0A);

  for (beat = 0; beat < 4; beat++) {
    int hit = (beat & 1) ? 0x08 : 0x10; /* snare on 2 and 4 */
    w(0xBD, 0x20 | hit | 0x01);         /* and a hi-hat on every one */
    ticks(6);
    w(0xBD, 0x20);
    ticks(1);
    w(0xBD, 0x21); /* the off beat's hi-hat */
    ticks(5);
    w(0xBD, 0x20);
    ticks(1);
  }
  w(0xBD, 0x00);
}

#endif /* SBTEST_H */
