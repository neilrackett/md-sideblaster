/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: sound.h
 * Description: MD/SideBlaster's OPL2 and OPL3, rendered on core 1 into a
 * ring in the cartridge window, which the ST's resident copies into a
 * DMA buffer.
 *
 * The ST paces it: every hook tick the resident copies what has been
 * rendered, sends the register writes a program has queued since the
 * last tick, and reports how far it has read and what is being heard;
 * core 1 renders that much more, placing each write a fixed latency
 * after the moment the program made it (sbstream.h). The window
 * addresses are mirrored by hand in target/atarist/src/userfw.s (SB_*),
 * which is assembled by a different toolchain.
 */

#ifndef SOUND_H
#define SOUND_H

#include <stdint.h>

/* Offsets from __rom_in_ram_start__, $FA0000 on the ST. */
#define SOUND_HEADER_OFFSET 0x2400u
#define SOUND_LEVELS_OFFSET 0x2500u /* SOUND_LEVEL_RECORDS records */
#define SOUND_RING_OFFSET 0x2800u
#define SOUND_RING_SIZE 0x4000u /* bytes, a power of 2 */

/* The header, in 16-bit words. */
#define SOUND_HDR_MAGIC 0   /* SOUND_MAGIC, once core 1 is running */
#define SOUND_HDR_VERSION 1 /* SOUND_VERSION */
#define SOUND_HDR_WRITE 2   /* ring offset rendered up to, in bytes */
#define SOUND_HDR_LOAD 3    /* core 1 busy over the last second, per mille */
#define SOUND_HDR_PEAK 4    /* the highest SOUND_HDR_LOAD so far */
#define SOUND_HDR_LATE 5    /* writes that arrived after their time */
#define SOUND_HDR_BAD 6     /* our frames that failed their checksum */
#define SOUND_HDR_OPENS 7   /* sessions started */
#define SOUND_HDR_WORST 8   /* the latest write, in frames (diagnostic) */
#define SOUND_MAGIC 0x5342  /* 'SB' */
#define SOUND_VERSION 2

/* Stereo, 8-bit signed, at the STE's 25,033 Hz DMA rate: a frame is two
 * bytes, left then right. An OPL2 (the OPL3's NEW bit clear) plays the
 * same on both. */
#define SOUND_RATE 25033u
#define SOUND_FRAME_BYTES 2u

/* What is playing, for visualisers: one record per SOUND_BLOCK_FRAMES of
 * the ring, written when the block is rendered. The ST picks the one for
 * the frame being heard, so a picture can follow the sound exactly
 * despite the latency. A record is SOUND_LEVEL_SIZE bytes, laid out as
 * struct blaster_levels after its seq (target/atarist/blaster/src/
 * blaster.h): level, beat, four bands, eighteen channels, padding. */
#define SOUND_BLOCK_FRAMES 512u /* 20.5 ms */
#define SOUND_LEVEL_SIZE 32u
#define SOUND_LEVEL_RECORDS \
  (SOUND_RING_SIZE / (SOUND_BLOCK_FRAMES * SOUND_FRAME_BYTES))

/* What the ST's DMA buffer holds (userfw.s SB_DMA_SIZE) and how far core
 * 1 renders ahead of the ST's read offset. A write is played
 * SOUND_LATENCY frames after the program made it: the buffer, the lead
 * and 768 frames (31 ms) of slack, because a write reaches the RP up to
 * a hook tick after it was made, and a program ticking from the VBL
 * beats against a hook on Timer C, its clock in 5 ms steps: EmuMD showed
 * writes up to 256 frames late with only 256 of slack. About 143 ms in
 * all. */
#define SOUND_DMA_BYTES 4096u
#define SOUND_LEAD_BYTES 1536u
#define SOUND_LATENCY                                                   \
  ((SOUND_DMA_BYTES + SOUND_LEAD_BYTES) / SOUND_FRAME_BYTES + 768u)

/* ROM3 command, one per hook tick while the device is open. Payload, in
 * words: the usual zero token (two words), the ST's ring read offset,
 * the ring offset being heard, the program's stream time now and at the
 * frame's first event (frames, low 16 bits), then the events
 * (sbstream.h). Core 1 reads these itself; chandler is told to ignore
 * the range. */
#define APP_SB_STREAM 0x5852
#define APP_SB_FIRST APP_SB_STREAM
#define APP_SB_LAST 0x585F

/* Start core 1. Once, on the way to the desktop, after the last settings
 * save: core 1 runs from flash, and settings.c writes it directly. */
void sound_start(void);

#endif /* SOUND_H */
