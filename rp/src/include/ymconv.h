/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: ymconv.h
 * Description: An OPL's music as notes on an ST's YM2149, for an ST with
 * no DMA sound that cannot spare the CPU for samples.
 *
 * The RP keeps the whole OPL running (dbopl), so every 5 ms it knows what
 * each of the 18 channels is playing and how loud it is now, envelopes
 * and all: the carrier's pitch from the channel's F-number, block and the
 * carrier's multiplier, and its loudness from its envelope and level.
 * The three loudest become the YM's three tones; in rhythm mode the
 * hi-hat, snare and cymbal become noise on one of them, the bass drum and
 * tom tones like any other. A voice keeps its YM channel while it stays
 * among the three, so notes are not handed back and forth. What it gives
 * is a chip-tune cover of the music, not the FM sound: square waves at the
 * right pitches and loudness, which the ST writes once a tick.
 *
 * SDK-free, so rp/test checks it on the host through the same dbopl.
 */

#ifndef YMCONV_H
#define YMCONV_H

#include <stdint.h>

#include "opl/dbopl.h"

#define YMCONV_NOISE 0x7F /* a YM channel playing the drums' noise */
#define YMCONV_REGS 11    /* the YM's registers 0-10 */

typedef struct {
  int8_t voice[3]; /* the OPL channel each YM channel plays, -1 none */
} ymconv_state;

void ymconv_reset(ymconv_state *s);

/* OPL channel c (0-17) in dbopl's chip: it keeps each bank's channels in
 * the order 0, 3, 1, 4, 2, 5, 6, 7, 8, so that a 4-op pair's halves sit
 * side by side. */
static inline const Channel *ymconv_channel(const Chip *chip, int c) {
  int bank = c >= 9 ? 9 : 0, i = c - bank;
  if (i < 6) i = (i % 3) * 2 + i / 3;
  return &chip->chan[bank + i];
}

/* An operator's loudness, 255 at full and 0 from 48 dB down (dbopl's
 * attenuation is in 3/16 dB), and 0 while it is off. The visualisers'
 * channel levels; >> 4, it is the YM's volume, whose steps are 3 dB. */
static inline uint8_t ymconv_level(const Operator *op) {
  uint32_t att = (uint32_t)op->volume + op->currentLevel;
  return (uint8_t)(op->state == OFF || att >= 256u ? 0 : 255u - att);
}

/* The YM's registers 0-10 for the chip as it is now: three tone periods
 * (fine, coarse), the noise period, the mixer's low six bits (a set bit
 * is off, as the YM has them; the ST keeps its own port bits 6 and 7) and
 * three volumes, 0-15. */
void ymconv_frame(ymconv_state *s, const Chip *chip, uint8_t out[YMCONV_REGS]);

#endif /* YMCONV_H */
