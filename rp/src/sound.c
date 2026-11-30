/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: sound.c
 * Description: MD/SideBlaster's OPL2 and OPL3, on core 1.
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
 * writes 8-bit stereo into a ring in the cartridge window, keeping
 * SOUND_LEAD_BYTES ahead of where the ST says it has read to. The ST
 * copies from the ring into the RAM buffer its DMA plays, so the ST's
 * clock sets the pace and the two cannot drift apart.
 *
 * A frame of the ring is one 16-bit word, left << 8 | right: the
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

#include <stdbool.h>
#include <string.h>

#include "chandler.h"
#include "commemul.h"
#include "constants.h"
#include "debug.h"
#include "opl/dbopl.h"
#include "pico/multicore.h"
#include "pico/time.h"
#include "sbstream.h"
#if PICO_ON_DEVICE
#include "pico/flash.h"
#endif

#define CHUNK 64u       /* frames a render step, at most */
#define IDLE_US 200000u /* no frame for this long: the device is closed */
#define SOUND_SHIFT 7   /* dbopl's mix down to 8 bits */
#define HDR_WORDS 6u    /* token (2), read, heard, now, first */
#define MAX_WORDS 1024u /* what is kept of one of our frames' payload */
#define ENV_HEARD 256u  /* attenuation (3/16 dB) below which a channel shows */

#define RING_MASK (SOUND_RING_SIZE - 1u)
#define BLOCK_BYTES (SOUND_BLOCK_FRAMES * SOUND_FRAME_BYTES)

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
  if (w == SBSTREAM_BANK0) {
    bank = 0;
  } else if (w == SBSTREAM_BANK1) {
    bank = 0x100;
  } else if (w == SBSTREAM_RESET) {
    chipReset();
  } else {
    Chip__WriteReg(&chip, bank | (w >> 8), (Bit8u)w);
  }
}

static void overflow(void *ctx, uint16_t w) {
  (void)ctx;
  apply(w);
}

/* ---- what is playing ----------------------------------------------- */

static sblevels levels;

/* An operator's loudness for the record: 255 at full, 0 from 48 dB down. */
static uint8_t opLevel(const Operator *op) {
  uint32_t att;
  if (op->state == OFF) return 0;
  att = (uint32_t)op->volume + op->currentLevel;
  return (uint8_t)(att >= ENV_HEARD ? 0 : 255u - att);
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
     * operators, which are four of the drums */
    uint8_t v = opLevel(&chip.chan[c].op[1]);
    if (rhythm && (c == 7 || c == 8)) {
      uint8_t v0 = opLevel(&chip.chan[c].op[0]);
      if (v0 > v) v = v0;
    }
    r.chan[c] = v;
  }
  w = window(SOUND_LEVELS_OFFSET +
             ((ringOff / BLOCK_BYTES) % SOUND_LEVEL_RECORDS) *
                 SOUND_LEVEL_SIZE);
  for (unsigned i = 0; i < SOUND_LEVEL_SIZE; i += 2)
    w[i / 2] = (uint16_t)((b[i] << 8) | b[i + 1]);
}

/* ---- rendering ----------------------------------------------------- */

static uint32_t frames;   /* rendered, ever: the stream's clock */
static uint16_t readOff;  /* the ST's, from its last frame */
static uint16_t writeOff; /* rendered up to */

/* dbopl's mix to 8 bits, with a soft knee: past KNEE, a quarter of the
 * rise gets through, so a loud mix squashes rather than clips, up to
 * about 1.7 times full scale. */
#define KNEE 96
static int8_t to8(int32_t v) {
  v >>= SOUND_SHIFT;
  if (v > KNEE) v = KNEE + ((v - KNEE) >> 2);
  if (v < -KNEE) v = -KNEE - ((-KNEE - v) >> 2);
  if (v > 127) v = 127;
  if (v < -127) v = -127;
  return (int8_t)v;
}

/* n frames (at most CHUNK, and never across a block) into the ring. */
static void renderFrames(uint32_t n) {
  volatile uint16_t *ring = window(SOUND_RING_OFFSET);

  if (chip.opl3Active) {
    Chip__GenerateBlock3(&chip, n, mix);
  } else {
    /* an OPL2 is mono: the same on both sides */
    Chip__GenerateBlock2(&chip, n, mix);
    for (uint32_t i = n; i-- > 0;) mix[2 * i] = mix[2 * i + 1] = mix[i];
  }
  for (uint32_t i = 0; i < n; i++) {
    int32_t l = mix[2 * i], r = mix[2 * i + 1];
    sblevels_add(&levels, (l + r) >> 1);
    ring[((writeOff & RING_MASK) / 2u) + i] =
        (uint16_t)(((uint8_t)to8(l) << 8) | (uint8_t)to8(r));
  }
  writeOff = (uint16_t)((writeOff + n * SOUND_FRAME_BYTES) & RING_MASK);
  frames += n;
  if (writeOff % BLOCK_BYTES == 0)
    finishBlock((writeOff + SOUND_RING_SIZE - BLOCK_BYTES) & RING_MASK);
}

static sbstream stream;

static void fill(void) {
  while (((uint32_t)(writeOff - readOff) & RING_MASK) < SOUND_LEAD_BYTES) {
    uint16_t pos = (uint16_t)frames;
    uint16_t w;
    uint32_t inBlock = SOUND_BLOCK_FRAMES -
                       (writeOff / SOUND_FRAME_BYTES) % SOUND_BLOCK_FRAMES;
    uint32_t n;

    while (sbstream_due(&stream, pos, &w)) apply(w);
    n = sbstream_until(&stream, pos, inBlock < CHUNK ? inBlock : CHUNK);
    renderFrames(n ? n : 1u);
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
  uint32_t heard;
  unsigned n;

  if (parser.command != APP_SB_STREAM || parser.got < HDR_WORDS) return;
  lastFrameUs = time_us_32();
  if (!streamOpen) {
    /* the ST starts reading where we had got to */
    streamOpen = true;
    header()[SOUND_HDR_OPENS] = ++opens;
    DPRINTF("sound: open\n");
    writeOff = p[2] & RING_MASK & ~3u;
    sbstream_reset(&stream);
    sblevels_reset(&levels);
    chipReset();
  }
  readOff = p[2] & RING_MASK & ~3u;
  heardOff = p[3] & RING_MASK;
  heard = frames - ((uint32_t)(writeOff - heardOff) & RING_MASK) /
                       SOUND_FRAME_BYTES;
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

#if PICO_ON_DEVICE
  flash_safe_execute_core_init();
#endif
  rom3Idx = commemul_writeIndex();
  header()[SOUND_HDR_MAGIC] = SOUND_MAGIC;

  while (true) {
    uint32_t t0 = time_us_32();

    commemul_pollFrom(&rom3Idx, sample);
    /* Signed, and from after the poll: a frame stamped during it is
     * later than t0, and an unsigned t0 - lastFrameUs would wrap to an
     * age of hours and close the stream on every big frame. */
    if (streamOpen && (int32_t)(time_us_32() - lastFrameUs) > (int32_t)IDLE_US) {
      streamOpen = false; /* closed, or the ST went away: silence */
      chipReset();
      DPRINTF("sound: closed\n");
    }
    if (streamOpen) fill();

    uint32_t t1 = time_us_32();
    busy += t1 - t0;
    if (t1 - windowStart >= 1000000u) {
      uint32_t load = (uint32_t)((uint64_t)busy * 1000u / (t1 - windowStart));
      if (load > peak) peak = load;
      header()[SOUND_HDR_LOAD] = (uint16_t)load;
      header()[SOUND_HDR_PEAK] = (uint16_t)peak;
      busy = 0;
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
  Chip__Setup(&chip, SOUND_RATE);
  chipReset();

  h[SOUND_HDR_MAGIC] = 0; /* core 1 sets it once it is reading ROM3 */
  h[SOUND_HDR_VERSION] = SOUND_VERSION;
  h[SOUND_HDR_WRITE] = 0;
  h[SOUND_HDR_LOAD] = 0;
  h[SOUND_HDR_PEAK] = 0;
  h[SOUND_HDR_LATE] = 0;
  h[SOUND_HDR_BAD] = 0;
  h[SOUND_HDR_OPENS] = 0;
  h[SOUND_HDR_WORST] = 0;
  memset((void *)window(SOUND_LEVELS_OFFSET), 0,
         SOUND_LEVEL_RECORDS * SOUND_LEVEL_SIZE);
  memset((void *)window(SOUND_RING_OFFSET), 0, SOUND_RING_SIZE);

  chandler_ignore(APP_SB_FIRST, APP_SB_LAST);
  multicore_launch_core1(core1Main);
  DPRINTF("sound: OPL3 on core 1, ring at $FA%04X\n",
          (unsigned)SOUND_RING_OFFSET);
}
