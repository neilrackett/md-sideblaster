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
#define SOUND_HDR_SPEED 9   /* samples core 1 rendered a ms, the last second */
#define SOUND_HDR_SLOWEST 10 /* the lowest SOUND_HDR_SPEED so far */
#define SOUND_HDR_GAP 11    /* longest between two reads of ROM3, in ms */
#define SOUND_MAGIC 0x5342  /* 'SB' */
#define SOUND_VERSION 3

/* How the sound reaches the ST, which the resident says in every frame.
 * A program picks it (adlibOpenAs); adlibOpen gives DMA where there is
 * DMA and notes where there is not. The chip always runs at SOUND_RATE:
 * setting it up for another rate is far too slow to do when a session
 * opens. An output at a lower rate takes a frame every SOUND_RATE / hz
 * samples, low-passed first (sound.c's lowpass), so what the rate cannot
 * carry does not fold back down as noise.
 *
 * DMA: stereo, 8-bit signed, at the DMA rate nearest the program's
 * (6,258, 12,517 or 25,033 Hz; 0 is 25,033): a ring frame is two bytes,
 * left then right, which the resident copies into the RAM buffer its DMA
 * loops over. An OPL2 (the OPL3's NEW bit clear) plays the same on both.
 *
 * YM: notes. SOUND_YM_HZ times a second the chip's state becomes a YM
 * register set (ymconv.h): a ring frame is the YM's registers 0-10 and
 * five bytes of padding, and the resident's hook writes the one for
 * _hz_200's now. Almost free on the ST.
 *
 * STREAM: samples through the YM, at the rate the program asked for,
 * which is Timer A's. A ring frame is three longs, $08 0 a 0, $09 0 b 0
 * and $0A 0 c 0, and four spare bytes: a Timer A interrupt on the ST
 * writes each long to $FF8800, a register select and its value, three
 * YM volumes that sum to the sample (BLASTER's table, ymtab.h).
 *
 * MIX: mono, 8-bit signed, at the program's rate (SOUND_MIX_MIN up to
 * SOUND_RATE; 0 is SOUND_MIX_DEF), for a program to mix with its own
 * sound: a ring frame is one byte, which the program's mixer reads with
 * adlibRead. How far it has read is what paces the RP, and is taken as
 * what is being heard. A byte's ST offset k is the RP's byte k ^ 1.
 *
 * Whatever the output, stream time is in samples at SOUND_RATE. */
#define SOUND_OUT_DMA 1
#define SOUND_OUT_YM 2
#define SOUND_OUT_STREAM 3
#define SOUND_OUT_MIX 4
#define SOUND_RATE 25033u /* the chip's, and the DMA's fastest */
#define SOUND_FRAME_BYTES 2u
#define SOUND_YM_HZ 200u /* _hz_200's */
#define SOUND_YM_FRAME_BYTES 16u
#define SOUND_YM_LEAD_FRAMES 8u /* 40 ms */
#define SOUND_STREAM_FRAME_BYTES 16u
#define SOUND_STREAM_MIN 2410u  /* Timer A at /4, data 255 */
#define SOUND_STREAM_MAX 19820u /* data 31 */
#define SOUND_MIX_MIN 2410u
#define SOUND_MIX_DEF 12517u
/* A mixer's reads reach the RP once a hook tick (20 ms), and it may read
 * a block of 20 ms or more at once, so the lead covers both, and then
 * some. */
#define SOUND_MIX_LEAD_MS 60u

/* What is playing, for visualisers: one record per block of the ring (a
 * power of 2 of bytes, 10-26 ms of sound; SOUND_BLOCK_FRAMES at 25,033
 * Hz DMA, and sound.c's configure has the rest), written when the block
 * is rendered. The ST picks the one for
 * the frame being heard, so a picture can follow the sound exactly
 * despite the latency. A record is SOUND_LEVEL_SIZE bytes, laid out as
 * struct blaster_levels after its seq (target/atarist/blaster/src/
 * blaster.h): level, beat, four bands, eighteen channels, padding. */
#define SOUND_BLOCK_FRAMES 512u /* 20.5 ms */
#define SOUND_LEVEL_SIZE 32u
#define SOUND_LEVEL_RECORDS \
  (SOUND_RING_SIZE / (SOUND_BLOCK_FRAMES * SOUND_FRAME_BYTES))

/* What the ST's DMA buffer holds at 25,033 Hz (userfw.s SB_DMA_SIZE) and
 * how far core 1 renders ahead of the ST's read offset; both are halved
 * at 12,517 Hz and quartered at 6,258, so the time is the same at every
 * rate. A write is played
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
 * frame's first event (samples at the session's rate, low 16 bits), the
 * output (SOUND_OUT_*) and its rate in Hz, then the events (sbstream.h).
 * Core 1 reads these itself; chandler is told to ignore the range. */
#define APP_SB_STREAM 0x5852
#define APP_SB_FIRST APP_SB_STREAM
#define APP_SB_LAST 0x585F

/* Start core 1. Once, on the way to the desktop, after the last settings
 * save: core 1 runs from flash, and settings.c writes it directly. */
void sound_start(void);

#endif /* SOUND_H */
