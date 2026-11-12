/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: sound.c
 * Description: MD/SideBlaster's OPL2, on core 1.
 *
 * Core 1 does nothing else, so core 0 (the cartridge commands and
 * Bluepad32, polled) is exactly as it was. It reads the ROM3 ring itself,
 * with its own position, for the APP_SB_* frames the ST's resident sends
 * once a tick; chandler on core 0 skips them. It renders emu8950 (taken
 * from md-doom) at the chip's own 49,716 Hz, averages it down to the
 * STE's 25,033 Hz, 8-bit mono, and writes it into a ring in the cartridge
 * window, keeping LEAD_BYTES ahead of where the ST says it has read to.
 * The ST copies from the ring into the RAM buffer its DMA plays, so the
 * ST's clock sets the pace and the two cannot drift apart.
 *
 * For now it plays a test pattern, an A major arpeggio, whenever the ST
 * has the device open: this is the first step, which measures what the
 * chip costs at 225 MHz. The ST's register writes come next.
 *
 * The ring's bytes are written in pairs, as 16-bit words: the cartridge
 * bus swaps the bytes of each word, so the ST sees the first of the pair
 * at the even address, where it should be.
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
#include "opl/emu8950.h"
#include "pico/multicore.h"
#include "pico/time.h"
#if PICO_ON_DEVICE
#include "pico/flash.h"
#endif

#define OPL_CLOCK 3579545u
#define OPL_RATE 49716u   /* the chip's own: OPL_CLOCK / 72 */
#define LEAD_BYTES 1024u  /* rendered ahead of the ST's read offset */
#define CHUNK 64u         /* output bytes a render step, a multiple of 4 */
#define IDLE_US 200000u   /* no frame for this long: the device is closed */
#define MUSIC_SHIFT 6     /* emu8950's sum down to 8 bits, as in md-doom */
#define KEEP_WORDS 8u     /* what is kept of one of our frames' payload */
#define NOTE_BYTES (SOUND_RATE / 4u) /* the test pattern's notes: 250 ms */

#define RING_MASK (SOUND_RING_SIZE - 1u)

_Static_assert((SOUND_RING_SIZE & RING_MASK) == 0, "ring size: a power of 2");
_Static_assert(SOUND_HEADER_OFFSET >= CHANDLER_APP_FREE_OFFSET + 0xA0,
               "sound header: clear of the Xpad block and its name");
_Static_assert(SOUND_RING_OFFSET >= SOUND_HEADER_OFFSET + 16,
               "sound ring: clear of the header");
_Static_assert(SOUND_RING_OFFSET + SOUND_RING_SIZE <=
                   CHANDLER_FRAMEBUFFER_OFFSET,
               "sound ring: below the terminal's framebuffer");

/* ---- the window ---------------------------------------------------- */

static volatile uint16_t *header(void) {
  return (volatile uint16_t *)((uintptr_t)&__rom_in_ram_start__ +
                               SOUND_HEADER_OFFSET);
}

static volatile uint16_t *ring(void) {
  return (volatile uint16_t *)((uintptr_t)&__rom_in_ram_start__ +
                               SOUND_RING_OFFSET);
}

/* ---- the chip ------------------------------------------------------ */

static OPL *opl;
static int32_t run[OPL_MD_RUN];
static uint32_t step;   /* chip samples an output sample, 16.16 */
static uint32_t decFrac;
static int32_t decSum;
static uint32_t decN;

/* n output samples: render the chip as needed and average it down. */
static void render(int8_t *out, uint32_t n) {
  uint32_t o = 0;

  while (o < n) {
    uint32_t k =
        (uint32_t)(((uint64_t)(n - o) * step - decFrac + 0xFFFFu) >> 16);
    if (k > OPL_MD_RUN) k = OPL_MD_RUN;
    if (k == 0) k = 1;
    OPL_calc_buffer_linear(opl, run, k);
    for (uint32_t i = 0; i < k; i++) {
      decSum += run[i];
      decN++;
      decFrac += 0x10000u;
      if (decFrac >= step) {
        decFrac -= step;
        if (o < n) {
          int32_t v = (decSum / (int32_t)decN) >> MUSIC_SHIFT;
          if (v > 127) v = 127;
          if (v < -127) v = -127;
          out[o++] = (int8_t)v;
        }
        decSum = 0;
        decN = 0;
      }
    }
  }
}

/* ---- the test pattern ---------------------------------------------- */

/* A4, C#5, E5, A5, as block << 10 | F-number: f = fnum * 49716 / 2^(20-block) */
static const uint16_t testNotes[] = {
    (4u << 10) | 580u, (4u << 10) | 731u, (4u << 10) | 869u, (5u << 10) | 580u};
static unsigned testNote;
static uint32_t testBytes;

static void testInstrument(void) {
  OPL_writeReg(opl, 0x01, 0x20); /* waveform select on */
  OPL_writeReg(opl, 0x20, 0x21); /* modulator: sustain, multiple 1 */
  OPL_writeReg(opl, 0x23, 0x21); /* carrier: the same */
  OPL_writeReg(opl, 0x40, 0x3F); /* modulator silent: a plain sine */
  OPL_writeReg(opl, 0x43, 0x08); /* carrier loud */
  OPL_writeReg(opl, 0x60, 0xF0); /* attack fast, no decay */
  OPL_writeReg(opl, 0x63, 0xF0);
  OPL_writeReg(opl, 0x80, 0x05); /* sustain at the top, quick release */
  OPL_writeReg(opl, 0x83, 0x05);
  OPL_writeReg(opl, 0xC0, 0x00); /* FM, no feedback */
}

static void testKey(void) {
  uint16_t f = testNotes[testNote];
  OPL_writeReg(opl, 0xB0, 0x00); /* key off */
  OPL_writeReg(opl, 0xA0, f & 0xFF);
  OPL_writeReg(opl, 0xB0, (uint8_t)(0x20 | ((f >> 10) << 2) | ((f >> 8) & 3)));
  testNote = (testNote + 1u) % (sizeof testNotes / sizeof testNotes[0]);
}

/* ---- the stream from the ST ---------------------------------------- */

static uint32_t rom3Idx;
static bool streamOpen;
static uint32_t lastFrameUs;
static uint16_t readOff;  /* the ST's, from its last frame */
static uint16_t writeOff; /* rendered up to */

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
  uint16_t payload[KEEP_WORDS];
} parser;

static void frame(void) {
  uint32_t now = time_us_32();

  if (parser.command != APP_SB_STREAM || parser.got < 3) return;
  readOff = parser.payload[2] & RING_MASK & ~3u;
  lastFrameUs = now;
  if (!streamOpen) {
    /* the ST starts reading where we had got to */
    streamOpen = true;
    writeOff = readOff;
    testNote = 0;
    testBytes = 0;
    testInstrument();
    testKey();
  }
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
      break;
    case P_PAYLOAD:
      if (parser.got < KEEP_WORDS) parser.payload[parser.got] = w;
      parser.got++;
      parser.sum = (uint16_t)(parser.sum + w);
      if (parser.got >= parser.words) parser.state = P_CHECKSUM;
      break;
    default:
      if (w == parser.sum) frame();
      parser.state = P_HEADER;
      break;
  }
}

/* ---- core 1 -------------------------------------------------------- */

static void fill(void) {
  volatile uint16_t *r = ring();
  int8_t out[CHUNK];

  while (((uint32_t)(writeOff - readOff) & RING_MASK) < LEAD_BYTES) {
    render(out, CHUNK);
    for (uint32_t i = 0; i < CHUNK; i += 2) {
      r[((writeOff + i) & RING_MASK) / 2u] =
          (uint16_t)(((uint8_t)out[i] << 8) | (uint8_t)out[i + 1]);
    }
    writeOff = (uint16_t)((writeOff + CHUNK) & RING_MASK);
    header()[SOUND_HDR_WRITE] = writeOff; /* after the samples */

    testBytes += CHUNK;
    if (testBytes >= NOTE_BYTES) {
      testBytes -= NOTE_BYTES;
      testKey();
    }
  }
}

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
    if (streamOpen && t0 - lastFrameUs > IDLE_US) {
      streamOpen = false;
      OPL_writeReg(opl, 0xB0, 0x00);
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

  /* on core 0: the heap is not core 1's to use */
  opl = OPL_new(OPL_CLOCK, OPL_RATE);
  if (!opl) {
    DPRINTF("sound: no memory for the OPL2\n");
    return;
  }
  OPL_reset(opl);
  step = (uint32_t)(((uint64_t)OPL_RATE << 16) / SOUND_RATE);

  h[SOUND_HDR_MAGIC] = 0; /* core 1 sets it once it is reading ROM3 */
  h[SOUND_HDR_VERSION] = SOUND_VERSION;
  h[SOUND_HDR_WRITE] = 0;
  h[SOUND_HDR_LOAD] = 0;
  h[SOUND_HDR_PEAK] = 0;
  memset((void *)ring(), 0, SOUND_RING_SIZE);

  chandler_ignore(APP_SB_FIRST, APP_SB_LAST);
  multicore_launch_core1(core1Main);
  DPRINTF("sound: OPL2 on core 1, ring at $FA%04X\n",
          (unsigned)SOUND_RING_OFFSET);
}
