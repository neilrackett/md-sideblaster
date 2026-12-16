/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: oplmidi.h
 * Description: MIDI played on MD/SideBlaster's OPL3, as a Sound Blaster's
 * FM chip played General MIDI: a MIDI byte stream in, OPL register
 * writes out. The voices are Chocolate Doom's i_oplmusic.c (DMX, as Doom
 * 1.9 had it, in its OPL3 mode: eighteen voices, panned), the
 * instruments a GENMIDI bank (genmidi.h, Freedoom's).
 *
 * No SDK, so rp/test checks it on the host.
 *
 * The chip is the program's until MIDI is used: the first channel
 * message after oplmidi_reset sets every register MIDI needs, OPL3 mode
 * included, and from then on the voices own all eighteen channels. A
 * program that writes the OPL itself as well gets what it asks for, and
 * fights the voices for the chip.
 *
 * What it understands: note off, note on (velocity 0 is off), program
 * change, pitch bend (its top seven bits, two semitones each way),
 * controllers 7 (volume), 10 (pan), 120 and 123 (all sound and all
 * notes off) and 121 (reset controllers: the bend). Channel 10 is the
 * drums, keys 35-81. Running status is kept; aftertouch, the other
 * controllers, system exclusive and system common messages are read
 * and dropped, and real-time bytes are ignored wherever they fall.
 */

#ifndef OPLMIDI_H
#define OPLMIDI_H

#include <stdbool.h>
#include <stdint.h>

#define OPLMIDI_VOICES 18   /* the OPL3's two-operator channels */
#define OPLMIDI_CHANNELS 16

/* reg is $000-$1FF: $100 and up are the OPL3's second bank. */
typedef void (*oplmidi_write_fn)(uint16_t reg, uint8_t val);

struct oplmidi_instr; /* a GENMIDI instrument, in oplmidi.c */

typedef struct {
  const struct oplmidi_instr *instrument;
  uint8_t volume; /* 0-127 */
  uint8_t pan;    /* the C0 register's output bits */
  int8_t bend;    /* -64..63, 32 a semitone */
} oplmidi_channel;

typedef struct {
  const struct oplmidi_instr *instr;
  oplmidi_channel *channel; /* NULL while free */
  uint16_t array;  /* 0, or $100 for the second bank */
  uint16_t freq;   /* A0 and B0 as last written, B0's key-on bit apart */
  uint8_t index;   /* 0-8 within its bank */
  uint8_t op1, op2;
  uint8_t instr_voice; /* 1: the second voice of a double instrument */
  uint8_t key, note;
  uint8_t note_volume;
  uint8_t car_volume, mod_volume; /* the level registers as written */
  uint8_t reg_pan;
} oplmidi_voice;

typedef struct {
  oplmidi_write_fn write;
  bool ready; /* the chip is set up for MIDI */

  /* the parser */
  uint8_t status; /* running status, or 0 */
  uint8_t data[2];
  uint8_t have;   /* data bytes so far */
  bool sysex;     /* inside one: data bytes are dropped */

  oplmidi_channel channels[OPLMIDI_CHANNELS];
  oplmidi_voice voices[OPLMIDI_VOICES];
  oplmidi_voice *free_list[OPLMIDI_VOICES];
  oplmidi_voice *alloced_list[OPLMIDI_VOICES]; /* oldest first */
  uint8_t free_num, alloced_num;
} oplmidi;

/* Start, writing the chip through write. */
void oplmidi_init(oplmidi *m, oplmidi_write_fn write);

/* A new session: the chip has just been reset. Every note is forgotten,
 * and the chip is set up again at the next channel message. */
void oplmidi_reset(oplmidi *m);

/* One byte of MIDI, as it would go down the cable. */
void oplmidi_byte(oplmidi *m, uint8_t b);

#endif /* OPLMIDI_H */
