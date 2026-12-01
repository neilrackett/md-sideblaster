/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: songwav.c
 * Description: Orb's music on the host, through the RP's own dbopl at
 * the RP's rate and scaling, to check it before it reaches an ST: a WAV
 * of exactly what the ST's DMA would play, and how much of it clips.
 *
 *   cc -O2 -I../src -I../../../../rp/src/opl songwav.c ../src/player.c \
 *       ../../../../rp/src/opl/dbopl.c -lm -o songwav
 *   ./songwav out.wav [seconds]
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dbopl.h"
#include "player.h"

#define RATE 25033
#define SHIFT 7 /* sound.c's SOUND_SHIFT */

static Chip chip;
static FILE *out;
static long frames, clipped, peak;
static double frac;
static int32_t mix[2048 * 2];

static void wr(long reg, long val) { Chip__WriteReg(&chip, (Bit32u)reg, (Bit8u)val); }

static int8_t to8(int32_t v) {
  if (abs(v) > peak) peak = abs(v);
  v = (v + (1 << (SHIFT - 1))) >> SHIFT; /* rounded, as sound.c */
  /* sound.c's soft knee */
  if (v > 96) v = 96 + ((v - 96) >> 2);
  if (v < -96) v = -96 - ((-96 - v) >> 2);
  if (v > 127 || v < -127) clipped++;
  if (v > 127) v = 127;
  if (v < -127) v = -127;
  return (int8_t)v;
}

static void delay(long us) {
  long n;
  frac += us * (double)RATE / 1e6;
  n = (long)frac;
  frac -= n;
  while (n > 0) {
    long k = n > 2048 ? 2048 : n;
    Chip__GenerateBlock3(&chip, (Bitu)k, mix);
    for (long i = 0; i < k * 2; i++) {
      int16_t s = (int16_t)(to8(mix[i]) * 256);
      fwrite(&s, 2, 1, out);
    }
    frames += k;
    n -= k;
  }
}

static void le32(uint32_t v) { fwrite(&v, 4, 1, out); }
static void le16(uint16_t v) { fwrite(&v, 2, 1, out); }

int main(int argc, char **argv) {
  struct player pl;
  long seconds = argc > 2 ? atol(argv[2]) : 130;

  out = fopen(argv[1], "wb");
  if (!out) return 1;
  fwrite("RIFF\0\0\0\0WAVEfmt ", 1, 16, out);
  le32(16);
  le16(1);
  le16(2);
  le32(RATE);
  le32(RATE * 4);
  le16(4);
  le16(16);
  fwrite("data\0\0\0\0", 1, 8, out);

  DBOPL_InitTables();
  Chip__Chip(&chip);
  Chip__Setup(&chip, RATE);
  player_start(&pl);
  for (long t = 0; t < seconds * 50; t++) player_run(&pl, 80, wr, delay);

  {
    uint32_t bytes = (uint32_t)frames * 4;
    fseek(out, 4, SEEK_SET);
    le32(36 + bytes);
    fseek(out, 40, SEEK_SET);
    le32(bytes);
  }
  fclose(out);
  printf("songwav: %ld s, peak %ld (8-bit full scale is %d), %.3f%% clipped\n",
         frames / RATE, peak, 127 << SHIFT, 100.0 * clipped / (frames * 2));
  return 0;
}
