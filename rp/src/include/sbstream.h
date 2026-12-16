/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: sbstream.h
 * Description: The decisions behind MD/SideBlaster's sound, free of the
 * SDK so rp/test can check them on the host: when each register write
 * from the ST is played, and what the visualiser levels say.
 *
 * Timing. A program calls adlibWrite as its music driver runs and
 * adlibDelay(us) as time passes between its ticks, so the stream it
 * makes is a log of what it did when. The resident sends what has
 * queued up once a hook tick, with the program's stream time (the sum of
 * its delays, in frames) now and at the first event, and the ring offset
 * being heard. Placing the stream so that "now" in it is SOUND_LATENCY
 * frames after what is being heard gives every write the same latency,
 * whatever the tick rates: the program's own (560 Hz, 70 Hz, the VBL)
 * and the hook's. The offset between the two is smoothed, so the
 * jitter of a program tick landing either side of a hook tick does not
 * reach the music, and it follows the ST's own DMA clock, so the two
 * cannot drift apart. A program that never calls adlibDelay has its
 * writes played SOUND_LATENCY after the tick that sent them.
 *
 * Events, one 16-bit word each, after the frame's header words:
 *   rr vv    write vv to register rr of the current bank (rr != 0)
 *   FF bb    the MIDI byte bb (oplmidi.h): no OPL3 register is $FF, so
 *            sound.c takes these for MIDI, and the resident drops a
 *            program's writes to $FF and $1FF
 *   00 01    bank 0 from here on (registers $000-$0FF)
 *   00 02    bank 1 from here on ($100-$1FF, the OPL3's second half)
 *   00 03 n  n frames pass (the next word)
 *   00 04    reset the chip: a program has just opened the device
 * Any other $00xx is ignored.
 */

#ifndef SBSTREAM_H
#define SBSTREAM_H

#include <stdbool.h>
#include <stdint.h>

#define SBSTREAM_BANK0 0x0001u
#define SBSTREAM_BANK1 0x0002u
#define SBSTREAM_DELAY 0x0003u
#define SBSTREAM_RESET 0x0004u

#define SBSTREAM_QUEUE 1024u        /* events waiting for their time */
#define SBSTREAM_RESYNC 1024        /* frames: a jump this big is taken */
#define SBSTREAM_STILL_FRAMES 3     /* frames without delays: no clock */
#define SBSTREAM_SMOOTH_SHIFT 4     /* the offset follows 1/16 a frame */

/* A queued event: the raw word, and the frame it is to be played at
 * (low 16 bits; comparisons are modulo 2^16, so the stream must never
 * run more than 32,767 frames, 1.3 s, ahead). */
typedef struct {
  uint16_t pos;
  uint16_t word;
} sbstream_event;

typedef struct {
  /* the clock */
  uint16_t latency; /* samples from heard to "now" in the stream */
  bool synced;
  bool moved;       /* the stream time has moved since the first frame */
  uint16_t offset;  /* frame = stream time + offset */
  uint16_t lastNow; /* the stream time the last frame reported */
  uint8_t still;    /* frames in a row in which it did not move */
  uint16_t lastPos; /* the latest frame anything was placed at */
  /* the events, oldest first. The ST never splits a delay from its
   * count across two frames. */
  sbstream_event q[SBSTREAM_QUEUE];
  uint16_t head; /* next to play */
  uint16_t tail; /* next free */
  uint32_t late;    /* played after their time */
  uint16_t worst;   /* the latest any was, in frames */
} sbstream;

/* Forget everything: a new session, with its latency in samples
 * (SOUND_LATENCY for DMA). */
void sbstream_reset(sbstream *s, uint16_t latency);

/* One frame from the ST. heard: the frame being heard on the ST (low 16
 * bits of the RP's own frame count); now, first: the program's stream
 * time at the hook and at the frame's first event; ev: the events. An
 * event that does not fit in the queue is handed to overflow at once,
 * so nothing is lost but its timing. */
void sbstream_frame(sbstream *s, uint16_t heard, uint16_t now, uint16_t first,
                    const uint16_t *ev, unsigned n,
                    void (*overflow)(void *ctx, uint16_t word), void *ctx);

/* Everything waiting, to play, oldest first, now: the music has moved
 * to another output, which has its own latency. */
void sbstream_flush(sbstream *s, void (*play)(void *ctx, uint16_t word),
                    void *ctx);

/* The next event due at or before frame pos, if there is one. */
bool sbstream_due(sbstream *s, uint16_t pos, uint16_t *word);

/* Frames from pos to the next queued event, or max if there is none
 * sooner. 0 when it is due now. */
uint32_t sbstream_until(const sbstream *s, uint16_t pos, uint32_t max);

/* ---- levels -------------------------------------------------------- */

#define SBLEVEL_BANDS 4
#define SBLEVEL_CHANNELS 18

/* What a block of output sounded like, in 0-255 units of 3/8 dB (so 255
 * is about 96 dB above a level of 1), except beat, which is how far the
 * bass has jumped above its recent average, and chan, which the caller
 * fills from the chip. Laid out as the window's record. */
typedef struct {
  uint8_t level;
  uint8_t beat;
  uint8_t band[SBLEVEL_BANDS]; /* bass, low mid, high mid, treble */
  uint8_t chan[SBLEVEL_CHANNELS];
  uint8_t reserved[8];
} sblevel_record;

typedef struct {
  int32_t lp[3];                 /* one-pole low passes, low to high */
  uint32_t sum[SBLEVEL_BANDS + 1];
  uint32_t n;
  uint16_t bassAvg;              /* the bass, averaged over blocks, x16 */
} sblevels;

void sblevels_reset(sblevels *l);

/* One frame of the mix, mono, as a 16-bit-ish sample. */
static inline void sblevels_add(sblevels *l, int32_t m) {
  int32_t b0, b1, b2, b3;
  l->lp[0] += (m - l->lp[0]) >> 5; /* about 125 Hz at 25 kHz */
  l->lp[1] += (m - l->lp[1]) >> 3; /* about 500 Hz */
  l->lp[2] += (m - l->lp[2]) >> 1; /* about 2 kHz */
  b0 = l->lp[0];
  b1 = l->lp[1] - l->lp[0];
  b2 = l->lp[2] - l->lp[1];
  b3 = m - l->lp[2];
  l->sum[0] += (uint32_t)(b0 < 0 ? -b0 : b0);
  l->sum[1] += (uint32_t)(b1 < 0 ? -b1 : b1);
  l->sum[2] += (uint32_t)(b2 < 0 ? -b2 : b2);
  l->sum[3] += (uint32_t)(b3 < 0 ? -b3 : b3);
  l->sum[4] += (uint32_t)(m < 0 ? -m : m);
  l->n++;
}

/* Close the block: fill everything but chan, and start the next. */
void sblevels_finish(sblevels *l, sblevel_record *r);

/* A level as 3/8 dB units above 1: 16 a doubling, so 0-255 spans 96 dB. */
uint8_t sblevels_log(uint32_t v);

#endif /* SBSTREAM_H */
