/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: sound.c
 * Description: MD/SideBlaster's OPL2 and OPL3, on core 1, and MIDI played
 * on it (oplmidi.h).
 *
 * Core 1 does nothing else, so core 0 (the cartridge commands and
 * Bluepad32, polled) is exactly as it was. It reads the ROM3 ring itself,
 * with its own position, for the APP_SB_* frames the ST's resident sends
 * once a tick; chandler on core 0 skips them. Each frame carries the
 * register writes a program has made since the last one, which
 * sbstream.c places in time, and says how far the ST has read, which
 * paces the rendering.
 *
 * The chip is DOSBox's dbopl, which is an OPL3 that starts as an OPL2,
 * drums and all. It renders straight at the STE's 25,033 Hz, rather than
 * at the chip's own 49,716 Hz and then down, which halves the work, and
 * writes what the session's output wants (sound.h) into a ring in the
 * cartridge window, keeping a lead ahead of where the ST says it has
 * read to. The ST copies from the ring as it plays, so the ST's clock
 * sets the pace and the two cannot drift apart.
 *
 * A DMA frame of the ring is one 16-bit word, left << 8 | right: the
 * cartridge bus swaps the bytes of each word, so the ST sees the left
 * sample at the even address, where its DMA wants it. The visualiser
 * records are written the same way, two bytes to a word.
 *
 * Flash: core 1 runs from it, so it registers as a lockout victim, which
 * lets BTstack's flash_safe_execute pause it while a pad's pairing keys
 * are saved. settings.c writes flash without that, which is why core 1
 * starts only after the last settings save.
 */

#include "sound.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

#include "chandler.h"
#include "commemul.h"
#include "constants.h"
#include "debug.h"
#include "pico/multicore.h"
#include "oplmidi.h"
#include "pico/time.h"
#include "sbstream.h"
#include "ymconv.h" /* and dbopl.h, which has no guard against twice */
/* BLASTER's table of three YM volumes for each 8-bit sample, which the
 * stream to an ST without DMA plays: one table for both. And the SBLA
 * API's levels, which a record is, after their seq. */
#include "../../target/atarist/blaster/src/blaster.h"
#include "../../target/atarist/blaster/src/ymtab.h"
#if PICO_ON_DEVICE
#include "pico/flash.h"
#endif

#define CHUNK 64u       /* frames a render step, at most */
#define IDLE_US 200000u /* no frame for this long: the device is closed */
#define SOUND_SHIFT 7   /* dbopl's mix down to 8 bits */
#define HDR_WORDS 8u    /* token (2), read, heard, now, first, out, rate */
#define MAX_WORDS 1024u /* what is kept of one of our frames' payload */

#define RING_MASK (SOUND_RING_SIZE - 1u)

_Static_assert((SOUND_RING_SIZE & RING_MASK) == 0, "ring size: a power of 2");
_Static_assert(SOUND_HEADER_OFFSET >= CHANDLER_APP_FREE_OFFSET + 0xA0,
               "sound header: clear of the Xpad block and its name");
_Static_assert(SOUND_LEVELS_OFFSET >= SOUND_HEADER_OFFSET + 32,
               "levels: clear of the header");
_Static_assert(SOUND_LEVELS_OFFSET + SOUND_LEVEL_RECORDS * SOUND_LEVEL_SIZE <=
                   SOUND_RING_OFFSET,
               "levels: clear of the ring");
_Static_assert(SOUND_RING_OFFSET + SOUND_RING_SIZE <=
                   CHANDLER_FRAMEBUFFER_OFFSET,
               "sound ring: below the terminal's framebuffer");
_Static_assert(sizeof(sblevel_record) == SOUND_LEVEL_SIZE,
               "a level record is the window's");
_Static_assert(offsetof(struct blaster_levels, level) == 2 &&
                   offsetof(struct blaster_levels, band) ==
                       2 + offsetof(sblevel_record, band) &&
                   offsetof(struct blaster_levels, chan) ==
                       2 + offsetof(sblevel_record, chan),
               "a level record is the API's levels after their seq");
_Static_assert(SOUND_BLOCK_FRAMES % CHUNK == 0, "a chunk never spans blocks");
_Static_assert(SOUND_LATENCY < 32768u, "the stream's positions are 16-bit");

/* ---- the window ---------------------------------------------------- */

static volatile uint16_t *window(uint32_t offset) {
  return (volatile uint16_t *)((uintptr_t)&__rom_in_ram_start__ + offset);
}

#define header() window(SOUND_HEADER_OFFSET)

/* ---- the chip ------------------------------------------------------ */

static Chip chip;
static uint16_t bank; /* 0, or 0x100 while the stream writes bank 1 */
static int32_t mix[CHUNK * 2];

/* MIDI, played on the same chip (oplmidi.h): the stream's $FFxx words. */
static oplmidi midi;

static void midiWrite(uint16_t reg, uint8_t val) {
  Chip__WriteReg(&chip, reg, val);
}

/* Everything keyed off and quiet, as a program expects to find a chip
 * it has just opened: both banks, rhythm and OPL3 mode off. Done with
 * register writes, because setting the chip up again from scratch takes
 * floating point that would stall the stream. */
static void chipReset(void) {
  for (uint32_t b = 0; b <= 0x100; b += 0x100) {
    for (uint32_t r = 0; r < 9; r++) Chip__WriteReg(&chip, b | (0xB0 + r), 0);
    for (uint32_t r = 0; r < 0x16; r++) {
      Chip__WriteReg(&chip, b | (0x40 + r), 0x3F); /* silent */
      Chip__WriteReg(&chip, b | (0x60 + r), 0xFF); /* fastest envelope */
      Chip__WriteReg(&chip, b | (0x80 + r), 0x0F);
      Chip__WriteReg(&chip, b | (0x20 + r), 0);
      Chip__WriteReg(&chip, b | (0xE0 + r), 0);
    }
    for (uint32_t r = 0; r < 9; r++) {
      Chip__WriteReg(&chip, b | (0xA0 + r), 0);
      Chip__WriteReg(&chip, b | (0xC0 + r), 0);
    }
  }
  Chip__WriteReg(&chip, 0xBD, 0);
  Chip__WriteReg(&chip, 0x104, 0);
  Chip__WriteReg(&chip, 0x105, 0);
  Chip__WriteReg(&chip, 0x08, 0);
  Chip__WriteReg(&chip, 0x01, 0);
  bank = 0;
}

static void apply(uint16_t w) {
  if (w >= 0xFF00u) {
    oplmidi_byte(&midi, (uint8_t)w);
  } else if (w == SBSTREAM_BANK0) {
    bank = 0;
  } else if (w == SBSTREAM_BANK1) {
    bank = 0x100;
  } else if (w == SBSTREAM_RESET) {
    chipReset();
    oplmidi_reset(&midi);
  } else {
    Chip__WriteReg(&chip, bank | (w >> 8), (Bit8u)w);
  }
}

static void overflow(void *ctx, uint16_t w) {
  (void)ctx;
  apply(w);
}

/* ---- the session's output ----------------------------------------- */

/* What the resident's frames say the ST does with the ring
 * (SOUND_OUT_*), and what follows from it. */
static struct {
  uint16_t out;        /* the frame's output and rate */
  uint16_t hz;         /* ring frames a second */
  uint16_t frameBytes; /* a ring frame */
  uint16_t leadBytes;  /* rendered ahead of the ST's read offset */
  uint16_t blockBytes; /* a level record's worth of ring */
  uint16_t latency;    /* samples, as sbstream.h has it */
} o;

/* Below SOUND_RATE: the mix low-passed before a ring frame is taken from
 * it, so what is above half the rate does not fold back down as noise:
 * an 8-pole Butterworth at 0.42 of the rate, four biquads in Q14.
 * Averaging the samples between frames left a stream's aliasing 20 dB
 * below the music, which was heard as a rustle; this is 38 dB. Samples
 * are 13 bits (the mix >> (SOUND_SHIFT - 5), clamped), which leaves the
 * sums 4 bits short of overflowing even at the clamp. A state for each
 * side: the mono outputs use the first. */
#define LP_FRAC 14
static struct {
  int32_t b0, a1, a2; /* b1 = 2 b0, b2 = b0 */
} lp[4];
typedef struct {
  int32_t x1, x2, y1, y2;
} lpstate;
static lpstate lpz[2][4];

/* Set up for an output at hz, its state cleared. Once a session, so the
 * float here is no cost. */
static void lowpassFor(uint16_t hz) {
  static const float q[4] = {0.50979558f, 0.60134489f, 0.89997622f,
                             2.56291545f};
  float k = tanf(3.14159265f * 0.42f * hz / SOUND_RATE);
  float one = (float)(1 << LP_FRAC);
  memset(lpz, 0, sizeof lpz);
  for (unsigned i = 0; i < 4; i++) {
    float n = 1.0f / (1.0f + k / q[i] + k * k);
    lp[i].b0 = (int32_t)(k * k * n * one + 0.5f);
    lp[i].a1 = (int32_t)(2.0f * (k * k - 1.0f) * n * one - 0.5f);
    lp[i].a2 = (int32_t)((1.0f - k / q[i] + k * k) * n * one + 0.5f);
  }
}

/* One sample of one side through the low-pass, in the mix's scale. */
static int32_t lowpass(lpstate *z, int32_t m) {
  int32_t x = m >> (SOUND_SHIFT - 5);
  if (x > 8191) x = 8191;
  if (x < -8191) x = -8191;
  for (unsigned i = 0; i < 4; i++) {
    int32_t y = (lp[i].b0 * (x + 2 * z[i].x1 + z[i].x2) - lp[i].a1 * z[i].y1 -
                 lp[i].a2 * z[i].y2 + (1 << (LP_FRAC - 1))) >>
                LP_FRAC; /* rounded, so the sections add no DC of their own */
    z[i].x2 = z[i].x1;
    z[i].x1 = x;
    z[i].y2 = z[i].y1;
    z[i].y1 = y;
    x = y;
  }
  return x * (1 << (SOUND_SHIFT - 5));
}

/* The largest power of 2 no more than n */
static uint16_t pow2Below(uint32_t n) {
  uint16_t p = 1;
  while (p * 2u <= n) p = (uint16_t)(p * 2u);
  return p;
}

/* A session's output, at the rate the resident settled. The latencies
 * are lead plus slack for a write to reach the RP (a hook tick, and the
 * beat of a program's own ticks against it): measured for DMA (sound.h),
 * the same reasoning for the others. A mix is laid out as the DMA is: an
 * ST buffer of up to 82 ms, and a lead of 30. Each output's level block
 * is a power of 2 of ring bytes, which the header tells the ST. */
static void configure(uint16_t out, uint16_t hz) {
  uint16_t lsh = 0;

  o.out = out;
  o.hz = hz;
  if (out == SOUND_OUT_YM) {
    o.frameBytes = SOUND_YM_FRAME_BYTES;
    o.leadBytes = SOUND_YM_LEAD_FRAMES * SOUND_YM_FRAME_BYTES;
    o.blockBytes = 4 * SOUND_YM_FRAME_BYTES; /* 20 ms */
    o.latency = (uint16_t)(SOUND_RATE * 70u / 1000u); /* 40 ms lead + 30 */
  } else if (out == SOUND_OUT_STREAM) {
    o.frameBytes = SOUND_STREAM_FRAME_BYTES;
    o.leadBytes = (uint16_t)(hz * 3u / 100u * SOUND_STREAM_FRAME_BYTES);
    /* 10-20 ms (13 at the slowest), inside the 30 ms lead, so the
     * record for what is heard is always finished */
    o.blockBytes =
        (uint16_t)(pow2Below(hz / 50u) * SOUND_STREAM_FRAME_BYTES);
    o.latency = (uint16_t)(SOUND_RATE * 75u / 1000u); /* 30 ms lead + 45 */
  } else if (out == SOUND_OUT_MIX) {
    o.frameBytes = 1;
    o.leadBytes = (uint16_t)((uint32_t)hz * SOUND_LEAD_BYTES /
                             (SOUND_RATE * SOUND_FRAME_BYTES));
    o.blockBytes = pow2Below(hz / 25u); /* 20-26 ms, as the DMA's */
    o.latency = SOUND_LATENCY;
  } else {
    /* the DMA, or one not known: its buffer (on the ST) and the lead cut
     * to the rate, so the time is the same at every rate */
    unsigned div = (SOUND_RATE + hz / 2u) / hz;
    o.out = SOUND_OUT_DMA;
    o.frameBytes = SOUND_FRAME_BYTES;
    o.leadBytes = (uint16_t)(SOUND_LEAD_BYTES / div);
    o.blockBytes = (uint16_t)(SOUND_BLOCK_FRAMES * SOUND_FRAME_BYTES / div);
    o.latency = SOUND_LATENCY;
  }
  while ((32u << lsh) < o.blockBytes) lsh++;
  header()[SOUND_HDR_LSH] = lsh;
  if (o.out != SOUND_OUT_YM && o.hz < SOUND_RATE) lowpassFor(o.hz);
}

/* ---- what is playing ----------------------------------------------- */

static sblevels levels;

/* n bytes into the window, two to a word, the first the ST's even one */
static void put(volatile uint16_t *w, const uint8_t *b, unsigned n) {
  for (unsigned i = 0; i < n; i += 2)
    w[i / 2] = (uint16_t)((b[i] << 8) | b[i + 1]);
}

static void finishBlock(uint32_t ringOff) {
  sblevel_record r;
  const uint8_t *b = (const uint8_t *)&r;
  volatile uint16_t *w;
  bool rhythm = (chip.regBD & 0x20) != 0;

  memset(&r, 0, sizeof r);
  sblevels_finish(&levels, &r);
  for (unsigned c = 0; c < SBLEVEL_CHANNELS; c++) {
    /* the carrier, and in rhythm mode both of channels 7 and 8's
     * operators, which are four of the drums; by OPL channel, which is
     * not dbopl's order */
    const Channel *ch = ymconv_channel(&chip, (int)c);
    uint8_t v = ymconv_level(&ch->op[1]);
    if (rhythm && (c == 7 || c == 8)) {
      uint8_t v0 = ymconv_level(&ch->op[0]);
      if (v0 > v) v = v0;
    }
    r.chan[c] = v;
  }
  w = window(SOUND_LEVELS_OFFSET +
             ((ringOff / o.blockBytes) % SOUND_LEVEL_RECORDS) *
                 SOUND_LEVEL_SIZE);
  put(w, b, SOUND_LEVEL_SIZE);
}

/* ---- rendering ----------------------------------------------------- */

static uint32_t samples;  /* rendered, ever: the stream's clock */
static struct {
  uint32_t phase; /* YM, STREAM: SOUND_RATE a ring frame, hz a sample */
  uint16_t n;     /* samples since the last ring frame */
} rs;
static uint16_t readOff;  /* the ST's, from its last frame */
static uint16_t writeOff; /* rendered up to */
static ymconv_state ym;

/* dbopl's mix to 8 bits, with a soft knee: past KNEE, a quarter of the
 * rise gets through, so a loud mix squashes rather than clips, up to
 * about 1.7 times full scale. */
#define KNEE 96
static int8_t to8(int32_t v) {
  /* rounded: truncating turned a near-silent mix into a flicker between
   * -1 and 0, which a stream's YM table made a steady rustle */
  v = (v + (1 << (SOUND_SHIFT - 1))) >> SOUND_SHIFT;
  if (v > KNEE) v = KNEE + ((v - KNEE) >> 2);
  if (v < -KNEE) v = -KNEE - ((-KNEE - v) >> 2);
  if (v > 127) v = 127;
  if (v < -127) v = -127;
  return (int8_t)v;
}

/* A ring frame is done: a level block's last finishes its record. */
static void advance(void) {
  writeOff = (uint16_t)((writeOff + o.frameBytes) & RING_MASK);
  if ((writeOff & (o.blockBytes - 1u)) == 0)
    finishBlock((writeOff + SOUND_RING_SIZE - o.blockBytes) & RING_MASK);
}

/* n samples (at most CHUNK, and for notes never past a set's sample)
 * into the ring, as the session's output has them. */
static void emit(uint32_t n) {
  volatile uint16_t *ring = window(SOUND_RING_OFFSET);

  if (chip.opl3Active) {
    Chip__GenerateBlock3(&chip, n, mix);
  } else {
    /* an OPL2 is mono: the same on both sides, low-passed once */
    Chip__GenerateBlock2(&chip, n, mix);
    for (uint32_t i = n; i-- > 0;) mix[2 * i] = mix[2 * i + 1] = mix[i];
  }
  for (uint32_t i = 0; i < n; i++) {
    int32_t l = mix[2 * i], r = mix[2 * i + 1];
    volatile uint16_t *at = ring + (writeOff & RING_MASK) / 2u;
    sblevels_add(&levels, (l + r) >> 1);
    /* a stream and a mix are mono, as the YM's three channels sum to
     * one sample; below the chip's rate, each side is low-passed */
    if (o.out == SOUND_OUT_STREAM || o.out == SOUND_OUT_MIX) l = r = (l + r) >> 1;
    if (o.out != SOUND_OUT_YM && o.hz < SOUND_RATE) {
      l = lowpass(lpz[0], l);
      r = o.out == SOUND_OUT_DMA && chip.opl3Active ? lowpass(lpz[1], r) : l;
    }
    /* a ring frame every SOUND_RATE / hz samples */
    rs.n++;
    rs.phase += o.hz;
    if (rs.phase < SOUND_RATE) continue;
    rs.phase -= SOUND_RATE;
    if (o.out == SOUND_OUT_DMA) {
      at[0] = (uint16_t)(((uint8_t)to8(l) << 8) | (uint8_t)to8(r));
    } else if (o.out == SOUND_OUT_MIX) {
      ((volatile uint8_t *)ring)[(writeOff & RING_MASK) ^ 1u] = (uint8_t)to8(l);
    } else if (o.out == SOUND_OUT_YM) {
      /* the chip as it is now: fill() ends a chunk on this sample */
      uint8_t f[SOUND_YM_FRAME_BYTES];
      memset(f, 0, sizeof f);
      ymconv_frame(&ym, &chip, f);
      put(at, f, sizeof f);
    } else {
      const uint8_t *v = ymtab_levels[(uint8_t)(to8(l) + 128)];
      at[0] = 0x0800u;
      at[1] = (uint16_t)(v[0] << 8);
      at[2] = 0x0900u;
      at[3] = (uint16_t)(v[1] << 8);
      at[4] = 0x0A00u;
      at[5] = (uint16_t)(v[2] << 8);
      at[6] = at[7] = 0;
    }
    rs.n = 0;
    advance();
  }
  samples += n;
}

static sbstream stream;

static void fill(void) {
  /* The ST has read past what we had rendered: the notes and a stream
   * read by the clock, and core 1 was held up for longer than the lead
   * (a flash write pauses it). Carry on from where the ST is, rather
   * than a ring's worth behind it. */
  if (((uint32_t)(writeOff - readOff) & RING_MASK) >
      o.leadBytes + CHUNK * o.frameBytes)
    writeOff = readOff;
  while (((uint32_t)(writeOff - readOff) & RING_MASK) < o.leadBytes) {
    uint16_t pos = (uint16_t)samples;
    uint16_t w;
    uint32_t room, n;

    while (sbstream_due(&stream, pos, &w)) apply(w);
    room = o.out == SOUND_OUT_YM
               ? (SOUND_RATE - rs.phase + o.hz - 1u) / o.hz
               : CHUNK;
    n = sbstream_until(&stream, pos, room < CHUNK ? room : CHUNK);
    emit(n ? n : 1u);
    header()[SOUND_HDR_WRITE] = writeOff; /* after the frames */
  }
  header()[SOUND_HDR_LATE] = (uint16_t)stream.late;
  header()[SOUND_HDR_WORST] = stream.worst;
}

/* ---- the stream from the ST ---------------------------------------- */

static uint32_t rom3Idx;
static bool streamOpen;
static uint32_t lastFrameUs;
static uint16_t badFrames, opens;

/* Core 1's own parser for the ROM3 protocol: header, command, size in
 * bytes (token included), payload words, checksum (command + size + every
 * payload word). Everything is parsed, so a payload word that happens to
 * be the header cannot throw it out of step, but only our frames are
 * kept. chandler's parser is not re-entrant, and it is core 0's. */
enum { P_HEADER, P_COMMAND, P_SIZE, P_PAYLOAD, P_CHECKSUM };

static struct {
  int state;
  uint16_t command;
  uint16_t words;
  uint16_t got;
  uint16_t sum;
  uint16_t payload[MAX_WORDS];
} parser;

static void frame(void) {
  uint16_t *p = parser.payload;
  uint16_t heardOff;
  uint32_t heard, ahead;
  unsigned n;

  if (parser.command != APP_SB_STREAM || parser.got < HDR_WORDS) return;
  lastFrameUs = time_us_32();
  if (!streamOpen || p[6] != o.out || p[7] != o.hz) {
    /* a session, or the music moved to a new output: the ST starts
     * reading where we had got to. A session starts with the chip
     * reset (the resident's first event); a move carries on, what was
     * waiting for its time played at once. */
    if (!streamOpen) {
      header()[SOUND_HDR_OPENS] = ++opens;
      DPRINTF("sound: open, output %u at %u Hz\n", p[6], p[7]);
    } else {
      sbstream_flush(&stream, overflow, NULL);
    }
    streamOpen = true;
    configure(p[6], p[7]);
    writeOff = (uint16_t)(p[2] & RING_MASK & ~(o.frameBytes - 1u));
    memset(&rs, 0, sizeof rs);
    sbstream_reset(&stream, o.latency);
    sblevels_reset(&levels);
    ymconv_reset(&ym);
  }
  readOff = (uint16_t)(p[2] & RING_MASK & ~(o.frameBytes - 1u));
  heardOff = p[3] & RING_MASK;
  /* what is heard, in samples: what we have rendered, less what is in
   * the ring ahead of it, and what is not yet in a ring frame */
  ahead = ((uint32_t)(writeOff - heardOff) & RING_MASK) / o.frameBytes;
  heard = samples - rs.n - ahead * SOUND_RATE / o.hz;
  n = (parser.got < MAX_WORDS ? parser.got : MAX_WORDS) - HDR_WORDS;
  sbstream_frame(&stream, (uint16_t)heard, p[4], p[5], &p[HDR_WORDS], n,
                 overflow, NULL);
}

static void sample(uint16_t s) {
  uint16_t w = (uint16_t)(s ^ CHANDLER_ADDRESS_HIGH_BIT);

  switch (parser.state) {
    case P_HEADER:
      if (w == PROTOCOL_HEADER) parser.state = P_COMMAND;
      break;
    case P_COMMAND:
      parser.command = w;
      parser.sum = w;
      parser.state = P_SIZE;
      break;
    case P_SIZE:
      parser.words = w / 2u;
      parser.got = 0;
      parser.sum = (uint16_t)(parser.sum + w);
      parser.state = parser.words ? P_PAYLOAD : P_CHECKSUM;
      /* No command is this long: a lost sample has put a payload word
       * here. Look for the next header rather than read on for up to
       * 32K words, which would swallow every frame meanwhile. */
      if (parser.words > MAX_WORDS) parser.state = P_HEADER;
      break;
    case P_PAYLOAD:
      if (parser.got < MAX_WORDS) parser.payload[parser.got] = w;
      parser.got++;
      parser.sum = (uint16_t)(parser.sum + w);
      if (parser.got >= parser.words) parser.state = P_CHECKSUM;
      break;
    default:
      if (w == parser.sum) {
        frame();
      } else if (parser.command == APP_SB_STREAM) {
        header()[SOUND_HDR_BAD] = ++badFrames;
      }
      parser.state = P_HEADER;
      break;
  }
}

/* ---- core 1 -------------------------------------------------------- */

static void core1Main(void) {
  uint32_t busy = 0, peak = 0;
  uint32_t windowStart = time_us_32();
  /* how fast the chip renders, and the longest core 1 went without
   * reading the ST's frames: on hardware, whether it keeps up */
  uint32_t renderUs = 0, rendered = 0, slowest = 0xFFFF, gap = 0;
  uint32_t lastPoll = windowStart;

#if PICO_ON_DEVICE
  flash_safe_execute_core_init();
#endif
  rom3Idx = commemul_writeIndex();
  header()[SOUND_HDR_MAGIC] = SOUND_MAGIC;

  while (true) {
    uint32_t t0 = time_us_32();

    if (t0 - lastPoll > gap) {
      gap = t0 - lastPoll;
      header()[SOUND_HDR_GAP] = (uint16_t)(gap / 1000u);
    }
    lastPoll = t0;
    commemul_pollFrom(&rom3Idx, sample);
    /* Signed, and from after the poll: a frame stamped during it is
     * later than t0, and an unsigned t0 - lastFrameUs would wrap to an
     * age of hours and close the stream on every big frame. */
    if (streamOpen && (int32_t)(time_us_32() - lastFrameUs) > (int32_t)IDLE_US) {
      streamOpen = false; /* closed, or the ST went away: silence */
      chipReset();
      DPRINTF("sound: closed\n");
    }
    if (streamOpen) {
      uint32_t s0 = samples, f0 = time_us_32();
      fill();
      renderUs += time_us_32() - f0;
      rendered += samples - s0;
    }

    uint32_t t1 = time_us_32();
    busy += t1 - t0;
    if (t1 - windowStart >= 1000000u) {
      uint32_t load = (uint32_t)((uint64_t)busy * 1000u / (t1 - windowStart));
      if (load > peak) peak = load;
      header()[SOUND_HDR_LOAD] = (uint16_t)load;
      header()[SOUND_HDR_PEAK] = (uint16_t)peak;
      if (rendered >= 2000u && renderUs > 0) {
        uint32_t speed = (uint32_t)((uint64_t)rendered * 1000u / renderUs);
        if (speed < slowest) slowest = speed;
        header()[SOUND_HDR_SPEED] = (uint16_t)speed;
        header()[SOUND_HDR_SLOWEST] = (uint16_t)slowest;
      }
      busy = 0;
      renderUs = 0;
      rendered = 0;
      windowStart = t1;
    }
    busy_wait_us_32(250);
  }
}

void sound_start(void) {
  static bool started;
  volatile uint16_t *h = header();

  if (started) return;
  started = true;

  /* on core 0, which has the time: the tables take floating point */
  DBOPL_InitTables();
  Chip__Chip(&chip);
  Chip__Setup(&chip, SOUND_RATE); /* a session's open resets it */
  oplmidi_init(&midi, midiWrite);

  /* everything 0, magic too: core 1 sets it once it is reading ROM3 */
  for (unsigned i = 0; i <= SOUND_HDR_GAP; i++) h[i] = 0;
  memset((void *)window(SOUND_LEVELS_OFFSET), 0,
         SOUND_LEVEL_RECORDS * SOUND_LEVEL_SIZE);
  memset((void *)window(SOUND_RING_OFFSET), 0, SOUND_RING_SIZE);

  chandler_ignore(APP_SB_STREAM, APP_SB_STREAM);
  multicore_launch_core1(core1Main);
  DPRINTF("sound: OPL3 on core 1, ring at $FA%04X\n",
          (unsigned)SOUND_RING_OFFSET);
}
