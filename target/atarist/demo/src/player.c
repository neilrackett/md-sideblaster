/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: player.c
 * Description: Orb's music player. See player.h; the stream's format is
 * described in tools/compose.py.
 */

#include "player.h"

#include "song.h"

#define OP_DELAY 0xF8
#define OP_LONG 0xF9
#define OP_BANK0 0xFA
#define OP_BANK1 0xFB
#define OP_END 0xFF

static const uint8_t *bar(uint16_t order) {
  return songData + songOffset[songOrder[order]];
}

void player_start(struct player *pl) {
  pl->order = 0;
  pl->p = bar(0);
  pl->bank = 0;
  pl->pending = 0;
}

void player_run(struct player *pl, uint32_t units, player_write wr,
                player_delay delay) {
  while (units) {
    if (pl->pending) {
      uint32_t d = pl->pending < units ? pl->pending : units;
      delay((long)(d * SONG_UNIT_US));
      pl->pending -= d;
      units -= d;
      continue;
    }
    switch (*pl->p) {
      case OP_DELAY:
        pl->pending = pl->p[1];
        pl->p += 2;
        break;
      case OP_LONG:
        pl->pending = (uint32_t)pl->p[1] << 8 | pl->p[2];
        pl->p += 3;
        break;
      case OP_BANK0:
        pl->bank = 0;
        pl->p++;
        break;
      case OP_BANK1:
        pl->bank = 0x100;
        pl->p++;
        break;
      case OP_END:
        pl->order = (uint16_t)((pl->order + 1) % SONG_ORDERS);
        pl->p = bar(pl->order);
        pl->bank = 0;
        break;
      default:
        wr((long)(pl->bank | pl->p[0]), (long)pl->p[1]);
        pl->p += 2;
        break;
    }
  }
}
