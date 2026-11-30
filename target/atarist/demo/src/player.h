/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: player.h
 * Description: Orb's music player: the register stream tools/compose.py
 * writes (song.h), played a stretch of time at a time. The writes and
 * the time between them go to the two functions given, which on the ST
 * are MD/SideBlaster's adlibWrite and adlibDelay, so the RP plays every
 * write exactly as far apart as the score has them, however coarse the
 * stretches are. The host's renderer (tools/songwav.c) plays the same
 * code through dbopl.
 */

#ifndef PLAYER_H
#define PLAYER_H

#include <stdint.h>

typedef void (*player_write)(long reg, long val);
typedef void (*player_delay)(long us);

struct player {
  const uint8_t *p;     /* the next byte */
  uint16_t order;       /* the bar playing */
  uint16_t bank;        /* 0, or 0x100 */
  uint32_t pending;     /* units (250 us) until the next write */
};

void player_start(struct player *pl);

/* Play `units` of music (250 us each), calling wr for every write and
 * delay for the time between them. */
void player_run(struct player *pl, uint32_t units, player_write wr,
                player_delay delay);

#endif /* PLAYER_H */
