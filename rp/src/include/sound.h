/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: sound.h
 * Description: MD/SideBlaster's OPL2, rendered on core 1 into a ring in
 * the cartridge window, which the ST's resident copies into a DMA buffer.
 *
 * The ST paces it: every hook tick the resident copies what has been
 * rendered and reports how far it has read, and core 1 renders that much
 * more. The window addresses are mirrored by hand in
 * target/atarist/src/userfw.s (SB_HEADER, SB_RING), which is assembled by
 * a different toolchain.
 */

#ifndef SOUND_H
#define SOUND_H

#include <stdint.h>

/* Offsets from __rom_in_ram_start__, $FA0000 on the ST. */
#define SOUND_HEADER_OFFSET 0x2400u
#define SOUND_RING_OFFSET 0x2800u
#define SOUND_RING_SIZE 0x2000u /* bytes, a power of 2 */

/* The header, in 16-bit words. */
#define SOUND_HDR_MAGIC 0   /* SOUND_MAGIC, once core 1 is running */
#define SOUND_HDR_VERSION 1 /* SOUND_VERSION */
#define SOUND_HDR_WRITE 2   /* ring offset rendered up to, in bytes */
#define SOUND_HDR_LOAD 3    /* core 1 busy over the last second, per mille */
#define SOUND_HDR_PEAK 4    /* the highest SOUND_HDR_LOAD so far */
#define SOUND_MAGIC 0x5342  /* 'SB' */
#define SOUND_VERSION 1

/* Mono, 8-bit signed, at the STE's 25,033 Hz DMA rate. */
#define SOUND_RATE 25033u

/* ROM3 command, one per hook tick while the device is open: the usual
 * zero token, then the ST's ring read offset in bytes. Core 1 reads these
 * itself; chandler is told to ignore the range. */
#define APP_SB_STREAM 0x5852
#define APP_SB_FIRST APP_SB_STREAM
#define APP_SB_LAST 0x585F

/* Start core 1. Once, on the way to the desktop, after the last settings
 * save: core 1 runs from flash, and settings.c writes it directly. */
void sound_start(void);

#endif /* SOUND_H */
