/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: sbstream.c
 * Description: MD/SideBlaster's stream scheduling and visualiser levels.
 * See sbstream.h. No SDK, so rp/test builds it on the host as it is.
 */

#include "sbstream.h"

#include <string.h>

#include "sound.h"

void sbstream_reset(sbstream *s, uint16_t latency) {
  memset(s, 0, sizeof *s);
  s->latency = latency;
}

void sbstream_flush(sbstream *s, void (*play)(void *ctx, uint16_t word),
                    void *ctx) {
  while (s->head != s->tail) {
    play(ctx, s->q[s->head].word);
    s->head = (uint16_t)((s->head + 1u) % SBSTREAM_QUEUE);
  }
}

static void put(sbstream *s, uint16_t pos, uint16_t word,
                void (*overflow)(void *ctx, uint16_t word), void *ctx) {
  uint16_t next = (uint16_t)((s->tail + 1u) % SBSTREAM_QUEUE);

  if (next == s->head) {
    /* Full: play everything now, oldest first, so the order survives
     * even though the timing does not. */
    sbstream_flush(s, overflow, ctx);
    overflow(ctx, word);
    return;
  }
  s->q[s->tail].pos = pos;
  s->q[s->tail].word = word;
  s->tail = next;
}

void sbstream_frame(sbstream *s, uint16_t heard, uint16_t now, uint16_t first,
                    const uint16_t *ev, unsigned n,
                    void (*overflow)(void *ctx, uint16_t word), void *ctx) {
  uint16_t est = (uint16_t)(heard + s->latency - now);
  uint16_t t = first;

  if (!s->synced) {
    s->synced = true;
    s->offset = est;
    s->still = 0;
  } else if (now == s->lastNow) {
    /* No time has passed in the stream: either a tick of the program's
     * fell between two of ours, or it does not keep time at all. After
     * a few, take the latter: play its writes a latency after now. And
     * before its time has ever moved, a program has said nothing about
     * where its ticks fall against ours (it opened, then did something
     * slow before starting its music): follow now until it does. */
    if (s->still < 255) s->still++;
    if (s->still >= SBSTREAM_STILL_FRAMES || !s->moved) s->offset = est;
  } else if (!s->moved) {
    /* its first tick: from here on its time is what to follow */
    s->moved = true;
    s->still = 0;
    s->offset = est;
  } else {
    int16_t d = (int16_t)(uint16_t)(est - s->offset);
    s->still = 0;
    if (d > SBSTREAM_RESYNC || d < -SBSTREAM_RESYNC) {
      s->offset = est; /* a pause, or a program that ran ahead */
    } else {
      s->offset = (uint16_t)(s->offset + d / (1 << SBSTREAM_SMOOTH_SHIFT));
    }
  }
  s->lastNow = now;

  for (unsigned i = 0; i < n; i++) {
    uint16_t w = ev[i];
    uint16_t pos;

    if ((w & 0xFF00u) == 0) {
      if (w == SBSTREAM_DELAY) {
        if (i + 1 < n) t = (uint16_t)(t + ev[++i]);
        continue;
      }
      if (w != SBSTREAM_BANK0 && w != SBSTREAM_BANK1 && w != SBSTREAM_RESET)
        continue;
    }
    /* Never earlier than what is still waiting: a smoothing step back
     * must not reorder writes. Only while something waits: after a lull
     * of 1.3 s, half the count's wrap, the last write placed reads as
     * later than this one, which would be held until the count came
     * round again, and the writes after it bunched up behind it. */
    pos = (uint16_t)(t + s->offset);
    if (s->head != s->tail && (int16_t)(uint16_t)(pos - s->lastPos) < 0)
      pos = s->lastPos;
    s->lastPos = pos;
    put(s, pos, w, overflow, ctx);
  }
}

bool sbstream_due(sbstream *s, uint16_t pos, uint16_t *word) {
  if (s->head == s->tail) return false;
  if ((int16_t)(uint16_t)(s->q[s->head].pos - pos) > 0) return false;
  if (s->q[s->head].pos != pos) {
    uint16_t by = (uint16_t)(pos - s->q[s->head].pos);
    s->late++;
    if (by > s->worst) s->worst = by;
  }
  *word = s->q[s->head].word;
  s->head = (uint16_t)((s->head + 1u) % SBSTREAM_QUEUE);
  return true;
}

uint32_t sbstream_until(const sbstream *s, uint16_t pos, uint32_t max) {
  int16_t d;

  if (s->head == s->tail) return max;
  d = (int16_t)(uint16_t)(s->q[s->head].pos - pos);
  if (d <= 0) return 0;
  return (uint32_t)d < max ? (uint32_t)d : max;
}

/* ---- levels -------------------------------------------------------- */

void sblevels_reset(sblevels *l) { memset(l, 0, sizeof *l); }

uint8_t sblevels_log(uint32_t v) {
  unsigned msb = 0;
  uint32_t r;

  if (v == 0) return 0;
  while ((v >> msb) > 1u) msb++;
  /* the four bits after the leading one, for a straight line between
   * doublings */
  r = msb * 16u + (msb >= 4 ? (v >> (msb - 4)) & 15u : (v << (4 - msb)) & 15u);
  return (uint8_t)(r > 255u ? 255u : r);
}

void sblevels_finish(sblevels *l, sblevel_record *r) {
  uint32_t n = l->n ? l->n : 1u;
  uint8_t bass;
  int32_t jump;

  r->level = sblevels_log(l->sum[4] / n);
  for (unsigned i = 0; i < SBLEVEL_BANDS; i++)
    r->band[i] = sblevels_log(l->sum[i] / n);

  /* A beat: the bass this block against its average over the last few
   * (an eighth each, about 160 ms). Both are x16, so a unit of jump is
   * 3/128 dB: the first 1.5 dB is ignored, as the average catching up
   * or a block's worth of ripple, and 7.5 dB above it is full scale. */
  bass = r->band[0];
  jump = (int32_t)bass * 16 - (int32_t)l->bassAvg - 64;
  r->beat = (uint8_t)(jump <= 0 ? 0 : jump > 255 ? 255 : jump);
  l->bassAvg = (uint16_t)((int32_t)l->bassAvg +
                          ((int32_t)bass * 16 - (int32_t)l->bassAvg + 4) / 8);

  memset(l->sum, 0, sizeof l->sum);
  l->n = 0;
}
