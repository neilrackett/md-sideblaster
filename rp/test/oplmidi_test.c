/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: oplmidi_test.c
 * Description: Host test for MIDI on the OPL3 (oplmidi.h): what the
 * bytes of a MIDI cable do to the chip's registers. Notes sound at their
 * pitch in Hz, running status and real-time bytes are handled, system
 * exclusive is dropped, a note goes off both ways, the voices run out as
 * DMX's did, and pan, programs, the bend, the drums and a reset do what
 * they should. Run it with `make -C rp/test`.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "include/genmidi.h"
#include "include/oplmidi.h"

static int failures;
static void check(int ok, const char *what) {
  printf("%-60s %s\n", what, ok ? "ok" : "FAIL");
  if (!ok) failures++;
}

static uint8_t regs[512];
static unsigned writes;

static void w(uint16_t reg, uint8_t val) {
  regs[reg & 0x1FF] = val;
  writes++;
}

static oplmidi m;

static void send(const uint8_t *b, unsigned n) {
  for (unsigned i = 0; i < n; i++) oplmidi_byte(&m, b[i]);
}
#define SEND(...)                                                          \
  do {                                                                     \
    const uint8_t b_[] = {__VA_ARGS__};                                    \
    send(b_, sizeof b_);                                                   \
  } while (0)

/* voice v's registers: 0-8 in the first bank, 9-17 in the second */
static uint16_t vreg(int v, int base) {
  return (uint16_t)((v < 9 ? 0 : 0x100) | (base + v % 9));
}

/* voice v's carrier operator's register at base */
static uint16_t carrier(int v, int base) {
  int i = v % 9;
  return (uint16_t)((v < 9 ? 0 : 0x100) | (base + (i / 3) * 8 + i % 3 + 3));
}

static int carrier_level(int v) { return regs[carrier(v, 0x40)] & 0x3F; }

static int keyed(int v) { return (regs[vreg(v, 0xB0)] & 0x20) != 0; }

static int keyed_count(void) {
  int n = 0;
  for (int v = 0; v < OPLMIDI_VOICES; v++) n += keyed(v);
  return n;
}

static int first_keyed(void) {
  for (int v = 0; v < OPLMIDI_VOICES; v++)
    if (keyed(v)) return v;
  return -1;
}

/* What voice v plays, in Hz: the OPL's F-number and block. */
static double hz(int v) {
  int fnum = regs[vreg(v, 0xA0)] | (regs[vreg(v, 0xB0)] & 3) << 8;
  int block = (regs[vreg(v, 0xB0)] >> 2) & 7;
  return fnum * 49716.0 / (1 << (20 - block));
}

/* An instrument's base note offset, from the bank as the lump has it.
 * DMX's frequency table plays note n at MIDI's n + 12, so the bank's
 * offsets are mostly -12. */
static int offset_of(int instr) {
  const uint8_t *p = genmidi + instr * 36 + 4 + 14;
  return (int16_t)(p[0] | p[1] << 8);
}

/* How many voices a note on an instrument takes: two if it is double. */
static int voices_of(int instr) { return genmidi[instr * 36] & 4 ? 2 : 1; }

static int near(double a, double b) { return fabs(a / b - 1.0) < 0.01; }

static void fresh(void) {
  memset(regs, 0, sizeof regs);
  writes = 0;
  oplmidi_init(&m, w);
}

int main(void) {
  fresh();
  SEND(0xF8, 0xFE);
  check(writes == 0, "nothing reaches the chip before a message");

  SEND(0x90, 69, 100);
  check(regs[0x105] == 1, "the first message puts the chip in OPL3 mode");
  int per = voices_of(0);
  check(keyed_count() == per, "a note on keys the piano's voices");
  int v = first_keyed();
  double a4 = 440.0 * pow(2.0, (offset_of(0) + 12) / 12.0);
  check(v >= 0 && near(hz(v), a4), "A4 sounds at 440 Hz, the bank's offset apart");
  check(v >= 0 && (regs[vreg(v, 0xC0)] & 0x30) == 0x30,
        "a centred note is in both outputs");

  SEND(0x80, 69, 0);
  check(keyed_count() == 0, "a note off releases it");

  SEND(0x90, 57, 100);
  v = first_keyed();
  check(v >= 0 && near(hz(v), a4 / 2), "A3 is an octave below");
  SEND(69, 100); /* running status */
  check(keyed_count() == 2 * per, "running status keys a second note");
  SEND(57, 0, 69, 0);
  check(keyed_count() == 0, "velocity 0 is a note off");

  SEND(0x90, 0xF8, 60, 0xFA, 100);
  check(keyed_count() == per,
        "real-time bytes inside a message are ignored");
  SEND(0xB0, 123, 0);
  check(keyed_count() == 0, "all notes off");

  SEND(0xF0, 0x7E, 0x7F, 0x09, 0x01, 0xF7);
  SEND(60, 100);
  check(keyed_count() == 0,
        "system exclusive is dropped, and ends running status");

  SEND(0x90, 69, 100);
  v = first_keyed();
  SEND(0xE0, 0, 127);
  check(v >= 0 && near(hz(v), a4 * pow(2.0, 63.0 / 32 / 12)),
        "a full bend up is two semitones");
  SEND(0xB0, 121, 0);
  check(v >= 0 && near(hz(v), a4), "reset controllers takes the bend off");
  SEND(0xB0, 123, 0);

  for (int k = 0; k < 19; k++) SEND(0x91, (uint8_t)(40 + k), 100);
  check(keyed_count() == OPLMIDI_VOICES,
        "a nineteenth note takes a voice: eighteen play");
  SEND(0xB1, 123, 0);
  check(keyed_count() == 0, "and all of them stop");

  SEND(0xB2, 10, 0, 0x92, 60, 100);
  v = first_keyed();
  check(v >= 0 && (regs[vreg(v, 0xC0)] & 0x30) == 0x10,
        "panned hard left: the left output alone");
  SEND(0xB2, 10, 127);
  check(v >= 0 && (regs[vreg(v, 0xC0)] & 0x30) == 0x20,
        "panned hard right, while it plays: the right alone");
  SEND(0xB2, 123, 0);

  SEND(0xC3, 33, 0x93, 45, 100); /* fingered bass */
  v = first_keyed();
  {
    /* flags, tuning, note, the modulator's six, feedback, then the
     * carrier's tremolo and attack */
    uint8_t car_attack = genmidi[33 * 36 + 4 + 7 + 1];
    check(v >= 0 && regs[carrier(v, 0x60)] == car_attack,
          "a program change gives new notes its instrument");
  }
  SEND(0xB3, 123, 0);

  SEND(0x99, 36, 127); /* bass drum, on channel 10 */
  check(keyed_count() >= 1, "a drum plays on channel 10");
  SEND(0x99, 36, 0, 20, 127);
  check(keyed_count() == 0, "a key outside the drums' 35-81 plays nothing");

  SEND(0x90, 64, 100);
  v = first_keyed();
  int loud = v >= 0 ? carrier_level(v) : 0;
  SEND(0xB0, 7, 0);
  check(v >= 0 && loud < 0x3F && carrier_level(v) == 0x3F && keyed(v),
        "volume 0 silences a playing note's carrier");
  SEND(0xB0, 123, 0, 0xB0, 7, 100);

  oplmidi_reset(&m);
  regs[0x105] = 0;
  writes = 0;
  SEND(0x40, 100);
  check(writes == 0, "after a reset, running status is gone");
  SEND(0x90, 69, 100);
  check(regs[0x105] == 1 && keyed_count() == per,
        "and the next message sets the chip up again");

  printf("%s\n", failures ? "FAILED" : "all passed");
  return failures != 0;
}
