/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: sbym.c
 * Description: MD/SideBlaster's OPL on an ST without DMA sound, from the
 * ST: adlibOpenAs, the OPL's notes on the YM, a stream of its samples
 * through the YM from Timer A, and what each costs the ST.
 *
 * For a plain ST with the Multi-device running MD/SideBlaster: run it
 * from AUTO, after SBEXIT.PRG if that is there. It prints PASS or FAIL
 * lines and then "SBYM-DONE <failures>". What it plays, which
 * emu/sbymtest.py checks in a recording, is the same music twice, first
 * as notes, then as an 8 kHz stream:
 *
 *   A4 (440 Hz) for 0.5 s; 0.24 s rest; E5 (659 Hz) for 0.5 s; 0.24 s
 *   rest; a bar of drums in rhythm mode, 1.04 s; 0.3 s of silence
 *
 * with 0.5 s of silence between the two, and after the stream's, a note
 * at 5 kHz for 0.5 s: above what 8 kHz can carry, so the RP's low-pass
 * should leave next to nothing of it, where folding back it would be
 * heard at 2.98 kHz. Then, silently, it measures
 * the CPU left to a program: idle, with notes playing, and streaming at
 * 6, 8, 10 and 12.5 kHz.
 */

#include "sbtest.h"

#define FRCLOCK (*(volatile uint32_t *)0x466)

/* 5,001 Hz: f = fnum * 49716 / 2^(20 - block) */
#define HIGH ((7 << 10) | 824)

static void music(void) {
  w(0x01, 0x20);
  sine(0, 0);
  w(0xC0, 0x00);
  keyOn(0, 0, A4);
  ticks(25);
  keyOff(0, 0, A4);
  ticks(12);
  keyOn(0, 0, E5);
  ticks(25);
  keyOff(0, 0, E5);
  ticks(12);
  drums();
  ticks(15);
}

/* ---- the YM, as SBEXIT left it --------------------------------------- */

static int ymQuiet(void) {
  return (Giaccess(0, 8) & 0x1F) == 0 && (Giaccess(0, 9) & 0x1F) == 0 &&
         (Giaccess(0, 10) & 0x1F) == 0;
}

/* ---- the serial port, which a stream must leave alone --------------- */

/* Timer D clocks the serial port: its control nibble, and its enable and
 * mask bits (IERB, IMRB bit 4). A stream that took it would stop the
 * modem port, and COMpad with it. */
static long serialState;

static long readSerial(void) {
  serialState = (long)(*(volatile uint8_t *)0xFFFFFA1DUL & 0x07) << 16 |
                (long)(*(volatile uint8_t *)0xFFFFFA09UL & 0x10) << 8 |
                (long)(*(volatile uint8_t *)0xFFFFFA15UL & 0x10);
  return 0;
}

static long serial(void) {
  (void)Supexec(readSerial);
  return serialState;
}

/* ---- what is left to a program -------------------------------------- */

static long benchVbls, benchCount;

/* Count round a loop for benchVbls VBLs, from the start of one. In
 * supervisor mode, for _frclock; interrupts run as they would. */
static long benchLoop(void) {
  uint32_t t = FRCLOCK, end;
  long n = 0;

  while (FRCLOCK == t)
    ;
  end = FRCLOCK + (uint32_t)benchVbls;
  while (FRCLOCK != end) n++;
  benchCount = n;
  return 0;
}

static long bench(void) {
  benchVbls = 50;
  (void)Supexec(benchLoop);
  return benchCount;
}

/* What playing costs, in tenths of a percent of the idle count. */
static void sayCost(const char *what, long idle, long busy) {
  long permille = 1000 - busy * 1000 / idle;

  say("SBYM: ");
  say(what);
  say(" costs ");
  sayDec(permille / 10);
  say(".");
  sayDec(permille % 10);
  say("% of the CPU\r\n");
}

int main(void) {
  long r, idle, busy;
  static const long rates[] = {6000, 8000, 10000, 12500};
  static const char *const names[] = {"a 6 kHz stream", "an 8 kHz stream",
                                      "a 10 kHz stream",
                                      "a 12.5 kHz stream"};
  int i;

  screenStart();
  if (!adlib_init() || adlib_api->version < 4 ||
      !(adlib_api->flags & BLASTER_FLAG_YM)) {
    say("SBYM: no MD/SideBlaster YM output (SBLA version 4)\r\n");
    say("SBYM-DONE 1\r\n");
    screenEnd();
    return 1;
  }
  logStart();
  sayMste();
  check(SB_HDR(SOUND_HDR_MAGIC) == SOUND_MAGIC, "the RP's sound header is there");
  check(!(cookie(0x5F534E44L) & 2), "this ST has no DMA sound"); /* _SND */

  /* SBEXIT, before us in AUTO, opened the device and ended without
   * closing it: by now its note should be off the YM. */
  for (i = 0; i < 10; i++) Vsync();
  check(ymQuiet(), "a program that ends without closing is closed");

  check(adlib_open_as(BLASTER_OUT_DMA, 0) == -2,
        "the DMA is refused where there is none");

  /* the OPL's notes on the YM */
  r = adlib_open_as(BLASTER_OUT_YM, 0);
  check(r == 200, "notes: 200 register sets a second");
  check(adlib_open_as(BLASTER_OUT_YM, 0) == -1, "and only one session");
  lastSeq = adlib_levels()->seq;
  music();
  adlib_close();
  check(seqMoves > 100 && maxChan0 > 150, "the levels follow the notes");
  for (i = 0; i < 25; i++) Vsync();
  check(ymQuiet(), "closing leaves the YM silent");

  /* the OPL's samples, through the YM from Timer A */
  busy = serial();
  r = adlib_open_as(BLASTER_OUT_STREAM, 8000);
  say("SBYM: an 8 kHz stream plays at ");
  sayDec(r);
  say(" Hz\r\n");
  check(r == 614400L / 77, "a stream: Timer A's nearest rate");
  seqMoves = maxChan0 = 0;
  lastSeq = adlib_levels()->seq;
  music();
  sine(0, 0);
  keyOn(0, 0, HIGH);
  ticks(25);
  keyOff(0, 0, HIGH);
  ticks(15);
  check(serial() == busy, "and the serial port's Timer D is left alone");
  adlib_close();
  check(seqMoves > 100 && maxChan0 > 150, "the levels follow the stream");
  for (i = 0; i < 25; i++) Vsync();
  check(ymQuiet(), "closing leaves the YM silent");

  sayRp("SBYM");
  check(SB_HDR(SOUND_HDR_LATE) < 4, "no write was played after its time");

  /* what each costs */
  idle = bench();
  say("SBYM: idle, ");
  sayDec(idle);
  say(" loops in a second\r\n");
  if (adlib_open_as(BLASTER_OUT_YM, 0) == 200) {
    sine(0, 0);
    keyOn(0, 0, A4);
    busy = bench();
    adlib_close();
    sayCost("notes", idle, busy);
  }
  for (i = 0; i < 4; i++) {
    if (adlib_open_as(BLASTER_OUT_STREAM, rates[i]) <= 0) continue;
    busy = bench();
    adlib_close();
    sayCost(names[i], idle, busy);
  }

  say("SBYM-DONE ");
  sayDec(failures);
  say("\r\n");
  screenEnd();
  return failures;
}
