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

#include "../../../../rp/src/include/selftest.h"
#include "../../../../rp/src/include/sound.h"
#define ADLIB_IMPLEMENTATION /* each test is one file */
#include "../src/adlib.h"

#define P_COOKIES (*(uint32_t *volatile *)0x5A0)

static int failures;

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

/* ---- the cartridge ------------------------------------------------- */

/* A Mega STE's cache keeps copies of what the cartridge said: reads come
 * back stale, and ROM3 words never reach the RP (MSTE_CACHE in userfw.s).
 * So every read of the window, and every word sent, is made in supervisor
 * mode with the cache off. */
#define MSTE_CACHE (*(volatile uint8_t *)0xFFFF8E21UL)
#define MCH_MEGASTE 0x00010010UL

static int mste = -1; /* a Mega STE: looked up by the first read */
static uint8_t msteWas;

/* In supervisor mode: a Mega STE's cache off, as it was in msteWas. */
static inline void cacheOff(void) {
  if (mste <= 0) return;
  msteWas = MSTE_CACHE;
  MSTE_CACHE = (uint8_t)(msteWas & ~1);
}

static inline void cacheBack(void) {
  if (mste > 0) MSTE_CACHE = msteWas;
}

static uint32_t cartAt;
static uint16_t cartWord;

static inline long cartRead(void) {
  cacheOff();
  cartWord = *(volatile uint16_t *)cartAt;
  cacheBack();
  return 0;
}

/* The word of the window at an offset from $FA0000. Called often: once
 * in the program, not inlined at every call. */
static __attribute__((noinline, unused)) uint16_t cart(uint32_t offset) {
  if (mste < 0) mste = cookie(0x5F4D4348L) == MCH_MEGASTE; /* _MCH */
  cartAt = 0xFA0000UL + offset;
  (void)Supexec(cartRead);
  return cartWord;
}

/* a word of the RP's sound header */
#define SB_HDR(i) cart(SOUND_HEADER_OFFSET + 2u * (i))

/* ---- the firmware's built-in tests (selftest.h) --------------------- */

/* Run by the firmware's built-in tests, every line said also goes to the
 * RP, which writes it to the SD card's test log. logStart() turns this on
 * once the cartridge is known to be there: the flag is read from it. */
#define SELFTEST_FLAG                                                    \
  (cart(SELFTEST_SHARED_VARIABLES + SELFTEST_FLAG_SLOT * 4 + 2) & 0xFF)
#define SELFTEST_ACK                                                     \
  cart(SELFTEST_SHARED_VARIABLES + SELFTEST_ACK_SLOT * 4 + 2)

static int logOn, logLen;
static uint16_t logSeq;
static char logLine[SELFTEST_LINE_MAX + 1];

/* Lines are numbered on from the RP's last (selftest.h). */
static inline void logStart(void) {
  logOn = SELFTEST_FLAG != 0;
  logSeq = SELFTEST_ACK;
}

/* One word to the RP: a read at its value from the middle of ROM3, as the
 * resident's res_send sends them. */
static inline void rom3(uint16_t w) {
  (void)*(volatile uint8_t *)(0xFB8000L + (int16_t)w);
}

/* The line so far as an APP_TEST_LOG command, in supervisor mode with
 * interrupts masked: the resident's hook sends the OPL's frames over ROM3
 * from an interrupt, and one landing inside a line would garble both.
 * A Mega STE's cache is off meanwhile. */
static inline long logSendMasked(void) {
  uint16_t n = (uint16_t)((logLen + 1) & ~1);
  uint16_t size = (uint16_t)(8 + n), sum, i, sr;

  __asm__ volatile("move.w %%sr,%0\n\tori.w #0x700,%%sr" : "=d"(sr) : : "memory");
  cacheOff();
  rom3(0xABCD);
  rom3(APP_TEST_LOG);
  rom3(size);
  rom3(0); /* the token */
  rom3(0);
  rom3(logSeq);
  rom3((uint16_t)logLen);
  sum = (uint16_t)(APP_TEST_LOG + size + logSeq + logLen);
  for (i = 0; i < n; i += 2) {
    uint16_t w = (uint16_t)((uint8_t)logLine[i] << 8 | (uint8_t)logLine[i + 1]);
    rom3(w);
    sum = (uint16_t)(sum + w);
  }
  rom3(sum);
  cacheBack();
  __asm__ volatile("move.w %0,%%sr" : : "d"(sr) : "memory");
  return 0;
}

/* Send the line, numbered, until the RP echoes its number: up to five
 * times, 200 ms apart (selftest.h). */
static inline void logSend(void) {
  int tries, t;

  logLine[logLen] = 0; /* the pad byte of an odd length */
  logSeq++;
  for (tries = 0; tries < 5 && SELFTEST_ACK != logSeq; tries++) {
    (void)Supexec(logSendMasked);
    for (t = 0; t < 10 && SELFTEST_ACK != logSeq; t++) Vsync();
  }
  logLen = 0;
}

static inline void say(const char *s) {
  (void)Cconws(s);
  if (!logOn) return;
  for (; *s; s++) {
    if (*s == '\n') logSend();
    else if (*s != '\r' && logLen < SELFTEST_LINE_MAX) logLine[logLen++] = *s;
  }
}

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

static inline long readMste(void) {
  msteWas = MSTE_CACHE;
  return 0;
}

/* On a Mega STE, its speed and cache: the built-in tests run SBTEST at
 * both settings there (userfw.s run_tests). */
static inline void sayMste(void) {
  if (mste <= 0) return;
  (void)Supexec(readMste);
  say(msteWas & 2 ? "Mega STE at 16 MHz, its cache " : "Mega STE at 8 MHz, its cache ");
  say(msteWas & 1 ? "on\r\n" : "off\r\n");
}

/* What the RP says of itself: core 1's load (per mille, over the last
 * second, and its peak), writes played after their time, our frames
 * that failed their checksum, sessions opened, and the latest a write
 * has been, in samples. On hardware these say whether core 1 keeps up. */
static inline void sayRp(const char *who) {
  say(who);
  say(": core 1 load ");
  sayDec(SB_HDR(SOUND_HDR_LOAD));
  say(" per mille, peak ");
  sayDec(SB_HDR(SOUND_HDR_PEAK));
  say("; late writes ");
  sayDec(SB_HDR(SOUND_HDR_LATE));
  say(", worst ");
  sayDec(SB_HDR(SOUND_HDR_WORST));
  say("\r\n");
  say(who);
  say(": bad frames ");
  sayDec(SB_HDR(SOUND_HDR_BAD));
  say("; sessions ");
  sayDec(SB_HDR(SOUND_HDR_OPENS));
  say("; longest without reading frames ");
  sayDec(SB_HDR(SOUND_HDR_GAP));
  say(" ms\r\n");
  say(who);
  say(": renders ");
  sayDec(SB_HDR(SOUND_HDR_SPEED));
  say(" samples a ms, slowest ");
  sayDec(SB_HDR(SOUND_HDR_SLOWEST));
  say(" (the DMA needs 25)\r\n");
}

/* The results need 80 columns: on a colour monitor, medium resolution,
 * with its text colour (3) set to low resolution's (15), as the
 * cartridge's own terminal does. screenEnd puts both back. */
static int16_t oldRez = -1, oldColour3;

static inline void screenStart(void) {
  int16_t ink;

  if (Getrez() != 0) return;
  oldRez = 0;
  ink = (int16_t)Setcolor(15, -1);
  oldColour3 = (int16_t)Setcolor(3, -1);
  (void)Setscreen(-1L, -1L, 1);
  (void)Setcolor(3, ink);
}

/* Built for hardware (-DHW_PAUSE), wait for a key first, so the results
 * stay on the screen; the emulator's tests run unattended. */
static inline void screenEnd(void) {
  if (logLen) logSend();
#ifdef HW_PAUSE
  say("Press a key\r\n");
  (void)Cnecin();
#endif
  if (oldRez < 0) return;
  (void)Setscreen(-1L, -1L, oldRez);
  (void)Setcolor(3, oldColour3);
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
