/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: sbtest.c
 * Description: MD/SideBlaster's OPL, from the ST: detection, the timed
 * register stream, the OPL3's second bank and stereo, rhythm mode, the
 * visualiser levels, and a program that ends without closing.
 *
 * For an STE, Mega STE, TT or Falcon with the Multi-device running
 * MD/SideBlaster: run it from AUTO, after SBEXIT.PRG if that is there.
 * It prints PASS or FAIL lines and then "SBTEST-DONE <failures>". What
 * it plays, which emu/sbtest.py checks in a recording, is:
 *
 *   0.0 s  silence while SBEXIT's leftovers are checked
 *   then   A4 (440 Hz) for 0.5 s, OPL2, both sides; 0.25 s rest
 *          a bar of drums in rhythm mode (bass, snare, hi-hat), 1 s
 *          OPL3: A4 on the left only, 0.5 s, then E5 (659 Hz) on the
 *          right only, 0.5 s; 0.3 s of silence
 *
 * Each step is timed with adlibDelay, a VBL (20 ms) at a time, as a
 * music driver would.
 */

#include <mint/osbind.h>
#include <stdint.h>

#include "../src/blaster.h"

/* rp/src/include/sound.h: the header, in 16-bit words, at $FA2400 */
#define SB_HEADER ((volatile uint16_t *)0xFA2400UL)
#define SB_HDR_MAGIC 0
#define SB_HDR_LOAD 3
#define SB_HDR_PEAK 4
#define SB_HDR_LATE 5
#define SB_MAGIC 0x5342

#define P_COOKIES (*(uint32_t *volatile *)0x5A0)
#define DMA_CTRL (*(volatile uint8_t *)0xFFFF8901UL)

static uint32_t sbla;
static uint8_t dmaCtrl;
static int failures;
static const struct blaster_api *api;

static void say(const char *s) { (void)Cconws(s); }

static void sayDec(long v) {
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

static void check(int ok, const char *what) {
  say(ok ? "PASS " : "FAIL ");
  say(what);
  say("\r\n");
  if (!ok) failures++;
}

static long findCookie(void) {
  uint32_t *c = P_COOKIES;

  for (; c && c[0]; c += 2)
    if (c[0] == BLASTER_ID) sbla = c[1];
  return 0;
}

static long readDma(void) {
  dmaCtrl = DMA_CTRL;
  return 0;
}

/* ---- the levels, watched while playing ----------------------------- */

static uint16_t lastSeq;
static int seqMoves, maxLevel, maxBeat, maxChan0, maxBass, maxTreble;

static void watch(void) {
  const struct blaster_levels *l = api->levels;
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

static void w(int reg, int val) { api->adlibWrite(reg, val); }

/* n VBLs of music time: wait for each, and say it has passed. */
static void ticks(int n) {
  while (n-- > 0) {
    Vsync();
    api->adlibDelay(20000);
    watch();
  }
}

/* a plain sine on channel ch's carrier (bank b: 0 or 0x100) */
static void sine(int b, int ch) {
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

static void keyOn(int b, int ch, int note) {
  w(b | (0xA0 + ch), note & 0xFF);
  w(b | (0xB0 + ch), 0x20 | ((note >> 10) << 2) | ((note >> 8) & 3));
}

static void keyOff(int b, int ch, int note) {
  w(b | (0xB0 + ch), ((note >> 10) << 2) | ((note >> 8) & 3));
}

static void drums(void) {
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

int main(void) {
  long s1, s2;
  int i;

  (void)Supexec(findCookie);
  api = (const struct blaster_api *)sbla;
  if (!api || api->version < 3 || !(api->flags & BLASTER_FLAG_OPL3) ||
      !api->adlibOpen || !api->adlibOut || !api->levels) {
    say("SBTEST: no MD/SideBlaster OPL3 (SBLA version 3)\r\n");
    say("SBTEST-DONE 1\r\n");
    return 1;
  }
  check(SB_HEADER[SB_HDR_MAGIC] == SB_MAGIC, "the RP's sound header is there");

  /* SBEXIT, before us in AUTO, opened the device and ended without
   * closing it: by now the DMA should be stopped. */
  for (i = 0; i < 10; i++) Vsync();
  (void)Supexec(readDma);
  check((dmaCtrl & 1) == 0, "a program that ends without closing is closed");

  /* AdLib detection, as the games do it, through the port shim. */
  api->adlibOut(0x388, 4);
  api->adlibOut(0x389, 0x60);
  api->adlibOut(0x388, 4);
  api->adlibOut(0x389, 0x80);
  s1 = api->adlibIn(0x388);
  api->adlibOut(0x388, 2);
  api->adlibOut(0x389, 0xFF);
  api->adlibOut(0x388, 4);
  api->adlibOut(0x389, 0x21);
  s2 = api->adlibIn(0x388);
  api->adlibOut(0x388, 4);
  api->adlibOut(0x389, 0x60);
  api->adlibOut(0x388, 4);
  api->adlibOut(0x389, 0x80);
  check((s1 & 0xE0) == 0 && (s2 & 0xE0) == 0xC0, "AdLib detection finds it");
  check((s2 & 0x06) == 0, "and the status says OPL3");
  check(api->adlibStatus() == 0, "an IRQ reset clears the status");

  if (api->adlibOpen() != 0) {
    check(0, "open");
    say("SBTEST-DONE 1\r\n");
    return 1;
  }
  lastSeq = api->levels->seq;

  /* OPL2: the NEW bit is clear after open, so this is mono, both sides */
  w(0x01, 0x20);
  sine(0, 0);
  w(0xC0, 0x00);
  keyOn(0, 0, A4);
  ticks(25);
  keyOff(0, 0, A4);
  ticks(12);

  drums();
  ticks(5);

  /* OPL3: stereo, from the second bank's register $105 */
  w(0x105, 0x01);
  sine(0, 0);
  w(0xC0, 0x10); /* left only */
  keyOn(0, 0, A4);
  ticks(25);
  keyOff(0, 0, A4);
  sine(0x100, 0); /* channel 9, in the second bank */
  w(0x1C0, 0x20); /* right only */
  keyOn(0x100, 0, E5);
  ticks(25);
  keyOff(0x100, 0, E5);
  ticks(15);

  say("SBTEST: levels moved ");
  sayDec(seqMoves);
  say(" times; max level ");
  sayDec(maxLevel);
  say(", channel 0 ");
  sayDec(maxChan0);
  say(", bass ");
  sayDec(maxBass);
  say(", treble ");
  sayDec(maxTreble);
  say(", beat ");
  sayDec(maxBeat);
  say("\r\n");
  check(seqMoves > 100, "the levels follow what is playing");
  check(maxLevel > 100 && maxChan0 > 150, "and show the notes");
  check(maxBeat > 100, "and the bass drum as a beat");

  api->adlibClose();
  say("SBTEST: core 1 load ");
  sayDec(SB_HEADER[SB_HDR_LOAD]);
  say(" per mille, peak ");
  sayDec(SB_HEADER[SB_HDR_PEAK]);
  say("; late writes ");
  sayDec(SB_HEADER[SB_HDR_LATE]);
  say("\r\n");
  check(SB_HEADER[SB_HDR_LATE] < 4, "no write was played after its time");

  say("SBTEST-DONE ");
  sayDec(failures);
  say("\r\n");
  return failures;
}
