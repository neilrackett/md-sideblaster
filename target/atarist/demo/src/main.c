/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: main.c
 * Description: Orb, an OPL3 music demo for MD/SideBlaster: an original
 * trance track played by the Multi-device's RP2040, and a sphere of dots
 * that moves to it, on an STE, Mega STE, TT or Falcon in low resolution.
 *
 * The music is a register stream (song.h, from tools/compose.py) that
 * the VBL plays through the SBLA cookie's adlibWrite and adlibDelay. The
 * sphere follows the SBLA levels, which say what is being heard rather
 * than what was just written, so the picture keeps time with the sound
 * the RP is playing 120 ms behind the writes.
 *
 * The screen: planes 0-2 are the dots (seven colours), and the text, in
 * colour 7 on lines the dots never reach; plane 3 is the glow behind
 * them, which the dots never touch, so erasing a dot clears planes 0-2
 * alone. Colour 0 and colour 8 (plane 3 alone) change every four lines,
 * from Timer B: the background's gradient and the glow's. Three screens
 * take turns, so the one being drawn is never on display.
 *
 * Built with -DLEVELS it only plays the music and prints the levels
 * twice a second, for tuning what drives the picture.
 */

#include <mint/osbind.h>
#include <stdint.h>
#include <string.h>

#include "../../blaster/src/blaster.h"
#include "player.h"
#include "tables.h"

#define LINES 200
#define MARGIN 24 /* lines above and below the screen that may be drawn */
#define BUF_BYTES ((LINES + 2 * MARGIN) * 160)
#define SCREENS 3
#define DUST 64
#define MAX_PLOTS (NLAT * NLON + DUST)
#define BANDS 51 /* colour 0 and 8 at the top, then every 4 lines */
#define SCALE_BYTES 65536L
#define RADIUS_PX 1.6  /* pixels a radius unit */
#define WAVE_MAX 9     /* radius units at full amplitude */
#define LEVELS_MAX 31

#define P_COOKIES (*(uint32_t *volatile *)0x5A0)
#define HZ200 (*(volatile uint32_t *)0x4BA)
#define VEC_VBL (*(void *volatile *)0x70)
#define VEC_TIMERB (*(void *volatile *)0x120)
#define MFP(r) (*(volatile uint8_t *)(0xFFFFFA00UL + (r)))
#define MFP_IERA 0x07
#define MFP_IMRA 0x13
#define MFP_TBCR 0x1B
#define MFP_TBDR 0x21
#define PALETTE ((volatile uint16_t *)0xFFFF8240UL)
/* A Mega STE's speed: bit 1 16 MHz, bit 0 its cache */
#define MSTE_SPEED (*(volatile uint8_t *)0xFFFF8E21UL)
#define MCH_MEGASTE 0x00010010UL

struct drawArgs {
  uint8_t *screen;
  uint16_t *erase;
  const uint8_t *entries;
  const uint16_t *phases;
  const int16_t *waves;
  const uint8_t *scale;
  const uint32_t *xtab;
  uint16_t base;
  uint16_t step;
  const uint16_t *dust;
  uint16_t ndust;
};

/* draw.S */
extern uint16_t *draw_frame(const struct drawArgs *a);
extern void erase_points(uint8_t *screen, uint16_t *from, uint16_t *to);
extern void copy_wave(int16_t *to, const int16_t *from);
extern void vbl_handler(void);
extern void timerb_handler(void);
extern void *vbl_old;
extern volatile uint32_t vbl_screen;
extern volatile uint32_t vbl_count;
extern volatile uint32_t vbl_flipped;
extern uint16_t *vbl_bands;
extern uint16_t vbl_palette[16];
extern uint16_t vbl_ste;

static const struct blaster_api *api;
static uint32_t sbla, mch;

/* ---- the music, from the VBL ---------------------------------------- */

static struct player pl;
static volatile uint8_t playing;
static volatile uint32_t lastHz; /* _hz_200 at the last VBL: main's clock */

void music_tick(void); /* draw.S calls it from the VBL */
void music_tick(void) {
  uint32_t now = HZ200, d = now - lastHz;

  lastHz = now;
  if (!playing) return;
  if (d > 20) d = 20; /* after a stall, carry on rather than rush */
  player_run(&pl, d * 20, api->adlibWrite, api->adlibDelay);
}

static void say(const char *s) { (void)Cconws(s); }

static long findCookies(void) {
  uint32_t *c = P_COOKIES;

  for (; c && c[0]; c += 2) {
    if (c[0] == BLASTER_ID) sbla = c[1];
    if (c[0] == 0x5F4D4348UL) mch = c[1]; /* '_MCH' */
  }
  return 0;
}

static int musicStart(void) {
  (void)Supexec(findCookies);
  api = (const struct blaster_api *)sbla;
  if (!api || api->version < 3 || !(api->flags & BLASTER_FLAG_OPL3) ||
      !api->levels) {
    say("Orb needs MD/SideBlaster's OPL3: a Multi-device running it,\r\n"
        "on a machine with DMA sound.\r\n");
    return 0;
  }
  if (api->adlibOpen() != 0) {
    say("Orb: the OPL3 would not open.\r\n");
    return 0;
  }
  player_start(&pl);
  return 1;
}

#ifdef LEVELS

/* ---- tuning: play, and print the levels ------------------------------ */

static long tickNow(void) {
  lastHz = HZ200;
  playing = 1;
  return 0;
}

static void putNum(unsigned v) {
  char b[6];
  int i = 5;
  b[i] = 0;
  do b[--i] = (char)('0' + v % 10), v /= 10; while (v && i);
  say(b + i);
}

static long hookVbl(void) {
  vbl_old = VEC_VBL;
  vbl_bands = 0;
  VEC_VBL = (void *)vbl_handler;
  return 0;
}

static long unhookVbl(void) {
  VEC_VBL = vbl_old;
  return 0;
}

int main(void) {
  static uint16_t dummyBands[BANDS * 2];
  int i, b;

  if (!musicStart()) return 1;
  vbl_bands = dummyBands;
  (void)Supexec(tickNow);
  (void)Supexec(hookVbl);
  for (i = 0; i < 80; i++) {
    const struct blaster_levels *l = api->levels;
    for (b = 0; b < 25; b++) Vsync();
    say("LV ");
    putNum(l->level);
    say(" b");
    putNum(l->beat);
    for (b = 0; b < 4; b++) say(" "), putNum(l->band[b]);
    say(" |");
    for (b = 0; b < 18; b++) say(" "), putNum(l->chan[b]);
    /* the RP's header: late writes, bad frames, sessions */
    say(" | late ");
    putNum(((volatile uint16_t *)0xFA2400UL)[5]);
    say(" bad ");
    putNum(((volatile uint16_t *)0xFA2400UL)[6]);
    say(" opens ");
    putNum(((volatile uint16_t *)0xFA2400UL)[7]);
    say(" worst ");
    putNum(((volatile uint16_t *)0xFA2400UL)[8]);
    say("\r\n");
  }
  playing = 0;
  (void)Supexec(unhookVbl);
  api->adlibClose();
  say("LEVELS-DONE\r\n");
  return 0;
}

#else

/* ---- the picture ----------------------------------------------------- */

static uint8_t *bufs[SCREENS];   /* each screen's first margin line */
static uint16_t *erase[SCREENS]; /* what was plotted into each */
static uint16_t *eraseEnd[SCREENS];
static uint8_t *scale;           /* the scale table's middle */
static uint32_t xtab[256];
static int16_t *waveRows;        /* LEVELS_MAX + 1 rows of 512 */
static int16_t waves[3 * 256];

static uint8_t *display(int k) { return bufs[k] + MARGIN * 160; }
static uint8_t *centre(int k) { return display(k) + (LINES / 2) * 160; }

/* An STE colour from 0-15 components: the low bit of each is the
 * STE's extra one, kept above the ST's three. */
#define STE4(v) (((v) >> 1) | (((v)&1) << 3))
static uint16_t rgb(int r, int g, int b) {
  return (uint16_t)(STE4(r) << 8 | STE4(g) << 4 | STE4(b));
}

static const uint8_t dotRgb[8][3] = {
    {0, 0, 0},    {3, 3, 10},  {6, 3, 10},  {9, 3, 8},
    {5, 10, 15},  {11, 7, 15}, {15, 6, 14}, {15, 13, 15},
};

/* The tables the 68000 would otherwise multiply for, at start-up. */
static void buildTables(void) {
  int r, u, l, i;

  /* scale: for radius r and direction u, dx * 4 and dy * 160, at
   * ((r << 8 | u) * 4) from the middle, as draw.S indexes it. Fixed
   * point, so the 68000's MULS does it: 1049/65536 is 1.6/100, and
   * 874/65536 that over 1.2. */
  for (r = 0; r < 64; r++) {
    for (u = 0; u < 256; u++) {
      int16_t vr = (int16_t)((int8_t)u * r);
      long px = ((long)vr * 1049 + 32768) >> 16;
      long py = ((long)vr * 874 + 32768) >> 16;
      if (px > 127) px = 127; /* the x table's reach */
      if (px < -128) px = -128;
      uint16_t at = (uint16_t)(((r << 8) | u) * 4);
      uint16_t *e = (uint16_t *)(scale + (int16_t)at);
      e[0] = (uint16_t)(px * 4);
      e[1] = (uint16_t)(py * 160);
    }
  }
  /* x: the mask and the chunk's offset for dx from the centre, which
   * draw.S reads from the middle of the table */
  for (i = -128; i < 128; i++) {
    int x = 160 + i;
    /* two pixels wide, but one at a chunk's last pixel */
    xtab[128 + i] = (uint32_t)(0xC000u >> (x & 15)) << 16 | (uint16_t)((x >> 4) * 8);
  }
  /* waves: level l's sine, << 8, twice over so a phase is a start */
  for (l = 0; l <= LEVELS_MAX; l++) {
    int16_t k = (int16_t)(WAVE_MAX * 256 * l / LEVELS_MAX);
    for (i = 0; i < 512; i++)
      waveRows[l * 512 + i] = (int16_t)(((long)sineTab[i & 255] * k) >> 15);
  }
}

/* Draw str into plane 3 at line y, column col (8 pixels each), from the
 * system font's 8x8. */
static const uint8_t *fontData;
static uint16_t fontWidth, fontFirst;

static void findFont(void) {
  void **fonts;
  const uint8_t *hdr;
  __asm__ volatile(".word 0xA000\n\tmove.l %%a1,%0"
                   : "=g"(fonts)
                   :
                   : "d0", "d1", "d2", "a0", "a1", "a2", "cc", "memory");
  hdr = (const uint8_t *)fonts[1];
  fontFirst = *(const uint16_t *)(hdr + 36);
  fontData = *(const uint8_t *const *)(hdr + 76);
  fontWidth = *(const uint16_t *)(hdr + 80);
}

/* In colour 7, planes 0-2: lines the dots and dust never reach, so
 * nothing erases it, and no raster band has to arrive on time for it. */
static void text(uint8_t *screen, int y, int col, const char *s) {
  for (; *s; s++, col++) {
    uint8_t *at = screen + y * 160 + (col >> 1) * 8 + (col & 1);
    int c = (uint8_t)*s - fontFirst, row;
    for (row = 0; row < 8; row++) {
      uint8_t bits = fontData[row * fontWidth + c];
      at[row * 160] = at[row * 160 + 2] = at[row * 160 + 4] = bits;
    }
  }
}

static void prepare(int k) {
  uint8_t *s = display(k);
  int y, c;

  memset(bufs[k], 0, BUF_BYTES);
  for (y = 0; y < LINES; y++)
    for (c = 0; c < 20; c++)
      *(uint16_t *)(s + y * 160 + c * 8 + 6) = haloTab[y * 20 + c];
  text(s, 4, 3, "MD/SideBlaster presents  O R B");
  text(s, 188, 1, "an OPL3 on the Multi-device's RP2040");
}

/* ---- the machine ------------------------------------------------------ */

static uint16_t oldPalette[16];
static uint8_t oldIera, oldImra, oldTbcr, oldTbdr, oldSpeed;
static void *oldTimerB;
static void *oldPhys, *oldLog;
static int16_t oldRez;

static long install(void) {
  int i;

  for (i = 0; i < 16; i++) oldPalette[i] = PALETTE[i];
  vbl_ste = mch >= 0x10000UL; /* STE, Mega STE, TT, Falcon */
  oldIera = MFP(MFP_IERA);
  oldImra = MFP(MFP_IMRA);
  oldTbcr = MFP(MFP_TBCR);
  oldTbdr = MFP(MFP_TBDR);
  oldTimerB = VEC_TIMERB;
  if (mch == MCH_MEGASTE) {
    oldSpeed = MSTE_SPEED;
    MSTE_SPEED = 3; /* 16 MHz and the cache: twice the dots a frame */
  }
  MFP(MFP_TBCR) = 0;
  VEC_TIMERB = (void *)timerb_handler;
  vbl_old = VEC_VBL;
  VEC_VBL = (void *)vbl_handler;
  MFP(MFP_IERA) |= 1;
  MFP(MFP_IMRA) |= 1;
  lastHz = HZ200;
  playing = 1;
  return 0;
}

static long uninstall(void) {
  int i;

  playing = 0;
  VEC_VBL = vbl_old;
  MFP(MFP_TBCR) = 0;
  VEC_TIMERB = oldTimerB;
  MFP(MFP_TBDR) = oldTbdr;
  MFP(MFP_IERA) = (uint8_t)((MFP(MFP_IERA) & ~1) | (oldIera & 1));
  MFP(MFP_IMRA) = (uint8_t)((MFP(MFP_IMRA) & ~1) | (oldImra & 1));
  MFP(MFP_TBCR) = oldTbcr;
  for (i = 0; i < 16; i++) PALETTE[i] = oldPalette[i];
  if (mch == MCH_MEGASTE) MSTE_SPEED = oldSpeed;
  return 0;
}

/* ---- a frame --------------------------------------------------------- */

/* Everything a frame would otherwise divide or multiply for, worked out
 * once: what the levels mean to the picture, the palettes a beat's flash
 * fades through, the background's bands for each brightness of the
 * glow, and where each grain of dust sits. A 68000 divides in 140
 * cycles at best and libgcc's 32-bit versions take far longer; a frame
 * of these was costing an eighth of the machine. */

#define FLASHES 17
#define GLOWS 16
static uint8_t mapLevel[256], mapBass[256], mapMid[256], mapTreble[256];
static uint16_t flashPal[FLASHES][16];
static uint16_t glowBands[GLOWS][BANDS * 2];

struct grain {
  uint16_t r;       /* radius << 8, as draw.S takes it */
  const uint8_t *e; /* its ring entry */
};
/* draw.S reads a word, then a long: the m68k's two-byte alignment */
typedef char grainIsSix[sizeof(struct grain) == 6 ? 1 : -1];
static struct grain grains[DUST];
static uint8_t grainAngle[DUST], grainRadius[DUST];

/* 0-255 levels, in 3/8 dB steps, onto 0-255: what is over floor, up to
 * span. The ranges are the ones Orb's music covers (ORBLV.PRG). */
static void buildMap(uint8_t *m, int floor, int span) {
  int v;
  for (v = 0; v < 256; v++) {
    int x = (v - floor) * 255 / span;
    m[v] = (uint8_t)(x < 0 ? 0 : x > 255 ? 255 : x);
  }
}

static void buildFrameTables(void) {
  int f, b, g, i;

  buildMap(mapLevel, 140, 50);
  buildMap(mapBass, 140, 45);
  buildMap(mapMid, 135, 45);
  buildMap(mapTreble, 100, 60);
  for (f = 0; f < FLASHES; f++) {
    for (b = 0; b < 16; b++) flashPal[f][b] = 0;
    for (b = 1; b < 8; b++) {
      int r = dotRgb[b][0], gr = dotRgb[b][1], bl = dotRgb[b][2];
      r += (15 - r) * f / 48; /* a beat lifts them a third of the way */
      gr += (15 - gr) * f / 48;
      bl += (15 - bl) * f / 48;
      flashPal[f][b] = flashPal[f][b + 8] = rgb(r, gr, bl);
    }
  }
  for (g = 0; g < GLOWS; g++) {
    for (b = 0; b < BANDS; b++) {
      int y = b * 4, d = y < 100 ? y : 200 - y;
      /* red and blue in step, so a band changes in brightness only */
      int bg = d / 20;               /* 0-5: black at the edges */
      int gl = 1 + d / 40 + g / 5;   /* the glow: dim, a little up with the music */
      glowBands[g][b * 2] = rgb(bg / 2, 0, bg);
      glowBands[g][b * 2 + 1] = rgb(gl * 2 / 3, 0, gl + 1);
    }
  }
  for (i = 0; i < DUST; i++) {
    int n = i >> 1;
    grainAngle[i] = (uint8_t)((n * RING * 2 / DUST + (n * 37 & 3)) & (RING - 1));
    grainRadius[i] = (uint8_t)(52 + n % 5);
  }
}

static void copyWave(int k, uint16_t level, uint16_t phase) {
  copy_wave(waves + k * 256, waveRows + level * 512 + phase);
}

static void meters(uint8_t *s, const uint8_t *chan) {
  int b, y;

  for (y = 166; y < 182; y++) {
    uint8_t *line = s + y * 160 + 5 * 8;
    for (b = 0; b < 10; b++) {
      *(uint32_t *)(line + b * 8) = 0;
      *(uint16_t *)(line + b * 8 + 4) = 0;
    }
  }
  for (b = 0; b < 18; b++) {
    int x = 88 + b * 8, h = chan[b] >> 4;
    uint16_t mask = (uint16_t)(0xF000u >> (x & 15));
    uint8_t *at = s + 181 * 160 + (x >> 4) * 8;
    for (y = 0; y < h; y++, at -= 160) {
      *(uint16_t *)at |= mask;
      *(uint16_t *)(at + 4) |= mask; /* colour 5 */
    }
  }
}

int main(void) {
  struct drawArgs a;
  uint8_t *mem;
  int k = 0, i;
  uint32_t lastT, freeAfter = 0;
  uint16_t spin = 0, ph0 = 0, ph1 = 0, ph2 = 0, dustA = 0, dustB = 0;
  uint16_t flash = 0, glow = 0;

  if (Getrez() == 2) {
    say("Orb needs a colour monitor.\r\n");
    return 1;
  }
  mem = (uint8_t *)Malloc(SCREENS * BUF_BYTES + 256 + SCALE_BYTES +
                          (LEVELS_MAX + 1) * 512L * 2 +
                          SCREENS * MAX_PLOTS * 2L);
  if (!mem) {
    say("Orb: not enough memory.\r\n");
    return 1;
  }
  if (!musicStart()) {
    Mfree(mem);
    return 1;
  }
  say("Orb: building tables...\r\n");
  {
    uint8_t *p = (uint8_t *)(((uint32_t)mem + 255) & ~255UL);
    for (i = 0; i < SCREENS; i++, p += BUF_BYTES) bufs[i] = p;
    scale = p + 32768L;
    p += SCALE_BYTES;
    waveRows = (int16_t *)p;
    p += (LEVELS_MAX + 1) * 512L * 2;
    for (i = 0; i < SCREENS; i++, p += MAX_PLOTS * 2L)
      eraseEnd[i] = erase[i] = (uint16_t *)p;
  }
  buildTables();
  buildFrameTables();
  findFont();

  oldPhys = Physbase();
  oldLog = Logbase();
  oldRez = Getrez();
  __asm__ volatile(".word 0xA00A" ::: "d0", "d1", "d2", "a0", "a1", "a2", "cc");
  Setscreen(display(0), display(0), 0); /* low res, which clears it */
  for (i = 0; i < SCREENS; i++) prepare(i);
  vbl_bands = glowBands[0]; /* before the VBL that reads it */
  (void)Supexec(findCookies);
  (void)Supexec(install);
  lastT = lastHz; /* _hz_200 is the supervisor's: the VBL copies it */

  a.phases = phaseTab;
  a.waves = waves;
  a.scale = scale;
  a.xtab = xtab + 128;
  a.dust = (const uint16_t *)grains;
  a.ndust = DUST;

  while (!Cconis()) {
    const struct blaster_levels *l = api->levels;
    uint32_t now = lastHz;
    uint16_t dt = (uint16_t)(now - lastT > 20 ? 20 : now - lastT);
    uint16_t bass, mid, treble, level, beat, extra;
    uint16_t seq;
    uint8_t chan[18];
    uint8_t lv[6];

    lastT = now;
    do {
      seq = l->seq;
      for (i = 0; i < 6; i++) lv[i] = (&l->level)[i];
      for (i = 0; i < 18; i++) chan[i] = l->chan[i];
    } while (seq != l->seq);
    level = mapLevel[lv[0]];
    beat = lv[1];
    bass = mapBass[lv[2]];
    mid = mapMid[lv[3] > lv[4] ? lv[3] : lv[4]];
    treble = mapTreble[lv[5]];

    /* the spin quickens with the music; the waves crawl over it */
    spin += dt * (24 + (level >> 3));
    if (spin >= NLON * SUB * 16) spin -= NLON * SUB * 16;
    ph0 += dt * (60 + (bass >> 2));
    ph1 += dt * 110;
    ph2 += dt * (200 + (treble >> 1));
    if (beat > 160 && flash < 10) flash = FLASHES - 1;
    else if (flash > 0) flash -= flash > 1 && dt > 4 ? 2 : 1;
    glow = (glow * 3 + (level >> 4) + 2) >> 2;

    erase_points(centre(k), erase[k], eraseEnd[k]);
    copyWave(0, (bass * LEVELS_MAX) >> 8, (ph0 >> 6) & 255);
    copyWave(1, (mid * 22) >> 8, (ph1 >> 6) & 255);
    copyWave(2, 4 + ((treble * 10) >> 8), (ph2 >> 6) & 255);
    {
      uint16_t sub = spin >> 4;
      a.entries = sphereTab + (sub & (SUB - 1)) * (NLAT * NLON * 3);
      a.step = sub >> 3; /* SUB is 8 */
    }
    a.base = (uint16_t)((34 + (bass >> 6) + (flash > 12 ? 2 : 0)) << 8);
    /* dust: two rings turning opposite ways, flung out by the treble */
    dustA += dt * (5 + (treble >> 5));
    dustB += dt * (4 + (level >> 5));
    extra = (treble >> 6) + (flash >> 2);
    for (i = 0; i < DUST; i += 2) {
      uint16_t ang = (grainAngle[i] + (dustA >> 3)) & (RING - 1);
      grains[i].r = (uint16_t)((grainRadius[i] + extra) << 8);
      grains[i].e = ringTab + ang * 3;
      ang = (grainAngle[i + 1] - (dustB >> 3)) & (RING - 1);
      grains[i + 1].r = (uint16_t)((grainRadius[i + 1] + extra) << 8);
      grains[i + 1].e = ringTab + (RING + ang) * 3;
    }
    meters(display(k), chan);
    a.screen = centre(k);
    a.erase = erase[k];
    eraseEnd[k] = draw_frame(&a);

    /* the palette: dots brightened by a beat, the glow by the level */
    for (i = 0; i < 16; i++) vbl_palette[i] = flashPal[flash][i];
    vbl_bands = glowBands[glow < GLOWS ? glow : GLOWS - 1];

    /* Show it from the next VBL, once the last one asked for has been
     * taken. The next screen is the one shown before that: off the
     * display from the VBL after the flip that replaced it. */
    while (vbl_screen) {
    }
    freeAfter = vbl_flipped;
    vbl_screen = (uint32_t)display(k);
    k = (k + 1) % SCREENS;
    while (vbl_count <= freeAfter) {
    }
  }
  (void)Cnecin();

  (void)Supexec(uninstall);
  Setscreen(oldLog, oldPhys, oldRez);
  __asm__ volatile(".word 0xA009" ::: "d0", "d1", "d2", "a0", "a1", "a2", "cc");
  api->adlibClose();
  Mfree(mem);
  return 0;
}

#endif
