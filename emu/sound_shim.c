/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: sound_shim.c
 * Description: EmuMD stand-ins for what sound.c added to commemul.c: a
 *              second reader of the ROM3 ring, for core 1. EmuMD leaves
 *              commemul.c out and keeps its own ring, whose pop consumes,
 *              so a second reader goes through its non-consuming peek,
 *              with a cursor of its own, as md-doom's glue does.
 */

#include <stdbool.h>
#include <stdint.h>

#include "commemul.h"
#include "mdfw.h"

/* Where a new reader starts: past everything already in the ring. */
uint32_t commemul_writeIndex(void) {
  uint32_t cursor = 0;
  uint16_t sample;
  while (mdfw_rom3_peek(&cursor, &sample)) {
  }
  return cursor;
}

void commemul_pollFrom(uint32_t *readIdx, CommEmulSampleCallback callback) {
  uint16_t sample;
  while (mdfw_rom3_peek(readIdx, &sample)) callback(sample);
}
