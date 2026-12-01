/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: ymconv.c
 * Description: An OPL's music as notes on the YM2149. See ymconv.h.
 */

#include "ymconv.h"

#include <string.h>

/* The YM tone period, 2 MHz / 16 / Hz, of a channel's carrier: Hz is
 * fnum * 49716 / 2^(20 - block) * m2 / 2, so the period is
 * (125000 * 2^21 / 49716) / (fnum * m2 * 2^block), one 32-bit divide. */
#define PERIOD_K 5272868u

/* the carrier multipliers, x2 (dbopl's FreqCreateTable) */
static const uint8_t mult2[16] = {1,  2,  4,  6,  8,  10, 12, 14,
                                  16, 18, 20, 20, 24, 24, 30, 30};

void ymconv_reset(ymconv_state *s) {
  s->voice[0] = s->voice[1] = s->voice[2] = -1;
}

static uint8_t volume(const Operator *op) { return ymconv_level(op) >> 4; }

/* 1-4095 */
static uint16_t period(const Channel *ch) {
  uint32_t den = (ch->chanData & 0x3FFu) * mult2[ch->op[1].reg20 & 15u]
                 << ((ch->chanData >> 10) & 7u);
  uint32_t p;
  if (den == 0) return 4095;
  p = (PERIOD_K + den / 2) / den;
  return (uint16_t)(p < 1 ? 1 : p > 4095 ? 4095 : p);
}

struct cand {
  int8_t ch;      /* OPL channel, or YMCONV_NOISE */
  uint8_t vol;
  uint16_t period;
};

static int bigger(uint8_t a, uint8_t b) { return a > b ? a : b; }

void ymconv_frame(ymconv_state *s, const Chip *chip, uint8_t out[YMCONV_REGS]) {
  struct cand c[20];
  int n = 0, nch = chip->opl3Active ? 18 : 9;
  int rhythm = (chip->regBD & 0x20) != 0;
  uint8_t noiseVol = 0, noisePeriod = 1, mixer = 0x3F;
  int chosen[3] = {-1, -1, -1};
  int used[20];

  for (int i = 0; i < nch; i++) {
    const Channel *ch = ymconv_channel(chip, i);
    uint8_t v = volume(&ch->op[1]);
    if (rhythm && i >= 6 && i <= 8) continue; /* the drums, below */
    if (ch->regC0 & 1) v = (uint8_t)bigger(v, volume(&ch->op[0]));
    if (!v) continue;
    c[n].ch = (int8_t)i;
    c[n].vol = v;
    c[n].period = period(ch);
    n++;
  }
  if (rhythm) {
    const Channel *bd = ymconv_channel(chip, 6), *hs = ymconv_channel(chip, 7);
    const Channel *tc = ymconv_channel(chip, 8);
    uint8_t v;
    /* the bass drum and the tom are tones */
    if ((v = volume(&bd->op[1])) != 0) {
      c[n].ch = 6, c[n].vol = v, c[n].period = period(bd), n++;
    }
    if ((v = volume(&tc->op[0])) != 0) {
      c[n].ch = 8, c[n].vol = v, c[n].period = period(tc), n++;
    }
    /* the hi-hat, snare and cymbal are noise: bright for the metal, a
     * little lower for the snare */
    {
      uint8_t hh = volume(&hs->op[0]), sd = volume(&hs->op[1]);
      uint8_t cy = volume(&tc->op[1]);
      noiseVol = (uint8_t)bigger(bigger(hh, sd), cy);
      noisePeriod = (uint8_t)(sd > hh && sd > cy ? 6 : 1);
    }
    if (noiseVol) {
      c[n].ch = YMCONV_NOISE, c[n].vol = noiseVol, c[n].period = 0, n++;
    }
  }

  /* the three loudest, earlier channels first on a tie */
  for (int i = 0; i < n; i++) used[i] = 0;
  {
    int best[3] = {-1, -1, -1};
    for (int k = 0; k < 3; k++) {
      for (int i = 0; i < n; i++) {
        if (used[i]) continue;
        if (best[k] < 0 || c[i].vol > c[best[k]].vol) best[k] = i;
      }
      if (best[k] >= 0) used[best[k]] = 1;
    }
    /* a voice keeps the YM channel it had */
    for (int i = 0; i < n; i++) used[i] = 0;
    for (int k = 0; k < 3; k++) {
      for (int j = 0; j < 3; j++) {
        if (best[j] >= 0 && !used[best[j]] && c[best[j]].ch == s->voice[k]) {
          chosen[k] = best[j];
          used[best[j]] = 1;
        }
      }
    }
    for (int j = 0; j < 3; j++) {
      if (best[j] < 0 || used[best[j]]) continue;
      for (int k = 0; k < 3; k++) {
        if (chosen[k] < 0) {
          chosen[k] = best[j];
          used[best[j]] = 1;
          break;
        }
      }
    }
  }

  memset(out, 0, YMCONV_REGS);
  for (int k = 0; k < 3; k++) {
    if (chosen[k] < 0) {
      s->voice[k] = -1;
      continue;
    }
    s->voice[k] = c[chosen[k]].ch;
    out[8 + k] = c[chosen[k]].vol;
    if (c[chosen[k]].ch == YMCONV_NOISE) {
      mixer &= (uint8_t)~(8u << k); /* noise on, tone off */
    } else {
      out[2 * k] = (uint8_t)c[chosen[k]].period;
      out[2 * k + 1] = (uint8_t)(c[chosen[k]].period >> 8);
      mixer &= (uint8_t)~(1u << k); /* tone on */
    }
  }
  out[6] = noisePeriod;
  out[7] = mixer;
}
