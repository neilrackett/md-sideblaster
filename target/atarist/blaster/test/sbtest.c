/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: sbtest.c
 * Description: MD/SideBlaster's OPL, from the ST: detection, the timed
 * register stream, the OPL3's second bank and stereo, rhythm mode, the
 * visualiser levels, a program that ends without closing, the DMA's
 * lower rates, the mix output read by a mixer of the program's own,
 * General MIDI through the MPU-401 shim, and what each output costs.
 *
 * For an STE, Mega STE, TT or Falcon with the Multi-device running
 * MD/SideBlaster: run it from the desktop or AUTO. It prints PASS or
 * FAIL lines and then "SBTEST-DONE <failures>", and writes them to
 * SBTEST.LOG in the current folder as it ends. What it plays, which
 * emu/sbtest.py checks in a recording, is:
 *
 *   0.0 s  a child process's note, about 330 Hz for 0.5 s, left open
 *          (runLeaver); silence while the resident closes it
 *   then   A4 (440 Hz) for 0.5 s, OPL2, both sides; 0.25 s rest
 *          a bar of drums in rhythm mode (bass, snare, hi-hat), 1 s
 *          OPL3: A4 on the left only, 0.5 s, then E5 (659 Hz) on the
 *          right only, 0.5 s; 0.3 s of silence
 *   then   A4 through the DMA at 12,517 Hz, 0.5 s; 0.3 s of silence
 *          A4 through the DMA at 6,258 Hz, 0.5 s; 0.3 s of silence
 *          E5 through the DMA at 12,517 Hz for 0.3 s, then held while
 *          the music moves into the mix, which this program plays
 *          through the DMA, mono at 12,517 Hz, for 0.5 s more (a gap of
 *          about 0.1 s between); 0.3 s of silence
 *   then   MIDI on the DMA: a square lead's A4 for 0.5 s, both sides; 0.3 s
 *          rest; A4 again panned hard left, 0.5 s; 0.3 s rest; a bass
 *          drum on channel 10, 0.5 s; 0.3 s of silence
 *   then   silence while what each output costs is measured
 *
 * Each step is timed with adlibDelay, a VBL (20 ms) at a time, as a
 * music driver would.
 */

#define SB_LOG "SBTEST.LOG"
#include "sbtest.h"

#define DMA_REG(a) (*(volatile uint8_t *)(0xFFFF8900UL + (a)))
#define DMA_CTRL DMA_REG(0x01)

static uint8_t dmaCtrl;

static long readDma(void) {
  dmaCtrl = DMA_CTRL;
  return 0;
}

/* ---- a mixer of the program's own, for the mix output --------------- */

/* As a game with sound effects has: a mono DMA buffer at 12,517 Hz,
 * refilled from the VBL with what the DMA has played. Its only voice is
 * the OPL, read with adlib_read. */
#define MIX_HZ 12517
#define MIX_BUF 1024 /* 82 ms */
static int16_t mixWords[MIX_BUF / 2]; /* even, for the DMA */
#define mixBuf ((int8_t *)mixWords)
static uint16_t mixW;
static long mixGot, mixAsked;
static void (**mixSlot)(void);

static void mixPump(void) {
  uint8_t h, m, l;
  uint16_t play, room;

  do {
    h = DMA_REG(0x09);
    m = DMA_REG(0x0B);
    l = DMA_REG(0x0D);
  } while (m != DMA_REG(0x0B) || h != DMA_REG(0x09));
  play = (uint16_t)((((uint32_t)h << 16 | (uint32_t)m << 8 | l) -
                     (uint32_t)mixBuf) &
                    (MIX_BUF - 1));
  room = (uint16_t)((play - mixW - 2) & (MIX_BUF - 2));
  while (room) {
    uint16_t n = room < MIX_BUF - mixW ? room : (uint16_t)(MIX_BUF - mixW);
    mixGot += adlib_read(mixBuf + mixW, n);
    mixAsked += n;
    mixW = (uint16_t)((mixW + n) & (MIX_BUF - 1));
    room = (uint16_t)(room - n);
  }
}

static void dmaAddr(int reg, uint32_t a) {
  DMA_REG(reg) = (uint8_t)(a >> 16);
  DMA_REG(reg + 2) = (uint8_t)(a >> 8);
  DMA_REG(reg + 4) = (uint8_t)a;
}

/* Start: silence in the buffer, the DMA looping over it, the pump in a
 * free _vblqueue slot. In supervisor mode. */
static long mixStart(void) {
  void (**q)(void) = *(void (***)(void))0x456;
  int n = *(volatile int16_t *)0x454, i;

  for (i = 0; i < MIX_BUF; i++) mixBuf[i] = 0;
  mixW = 0;
  DMA_CTRL = 0;
  dmaAddr(0x03, (uint32_t)mixBuf);
  dmaAddr(0x0F, (uint32_t)mixBuf + MIX_BUF);
  DMA_REG(0x21) = 0x81; /* mono, 12,517 Hz */
  DMA_CTRL = 3;
  for (i = 0; i < n; i++) {
    if (!q[i]) {
      mixSlot = &q[i];
      *mixSlot = mixPump;
      break;
    }
  }
  return 0;
}

static long mixStop(void) {
  if (mixSlot) *mixSlot = 0;
  mixSlot = 0;
  DMA_CTRL = 0;
  return 0;
}

/* A MIDI message to the MPU-401's data port. */
static void mpuSend(const uint8_t *b, int n) {
  while (n-- > 0) mpu401_outb(0x330, *b++);
}
#define MPU(...)                                    \
  mpuSend((const uint8_t[]){__VA_ARGS__},           \
          sizeof((const uint8_t[]){__VA_ARGS__}))

/* A note for 0.5 s through the session just opened, then 0.3 s of rest. */
static void note(int which) {
  sine(0, 0);
  w(0xC0, 0x00);
  keyOn(0, 0, which);
  ticks(25);
  keyOff(0, 0, which);
  ticks(15);
}

int main(void) {
  long s1, s2;
  int i;

  screenStart();
  if (!adlib_init() || !(adlib_api->flags & BLASTER_FLAG_OPL3)) {
    say("SBTEST: no MD/SideBlaster OPL3\r\n");
    say("SBTEST-DONE 1\r\n");
    screenEnd();
    return 1;
  }
  check(SB_HDR(SOUND_HDR_MAGIC) == SOUND_MAGIC, "the RP's sound header is there");

  /* A child opens the device and ends without closing it: once we run
   * again, the DMA should be stopped. */
  check(runLeaver(), "a child process ran");
  for (i = 0; i < 10; i++) Vsync();
  (void)Supexec(readDma);
  check((dmaCtrl & 1) == 0, "a program that ends without closing is closed");

  /* AdLib detection, as the games do it, through the port shim. */
  adlib_outb(0x388, 4);
  adlib_outb(0x389, 0x60);
  adlib_outb(0x388, 4);
  adlib_outb(0x389, 0x80);
  s1 = adlib_inb(0x388);
  adlib_outb(0x388, 2);
  adlib_outb(0x389, 0xFF);
  adlib_outb(0x388, 4);
  adlib_outb(0x389, 0x21);
  s2 = adlib_inb(0x388);
  adlib_outb(0x388, 4);
  adlib_outb(0x389, 0x60);
  adlib_outb(0x388, 4);
  adlib_outb(0x389, 0x80);
  check((s1 & 0xE0) == 0 && (s2 & 0xE0) == 0xC0, "AdLib detection finds it");
  check((s2 & 0x06) == 0, "and the status says OPL3");
  check(adlib_status() == 0, "an IRQ reset clears the status");

  if (adlib_open() < 0) {
    check(0, "open");
    say("SBTEST-DONE 1\r\n");
    screenEnd();
    return 1;
  }
  lastSeq = adlib_levels()->seq;

  /* OPL2: the NEW bit is clear after open, so this is mono, both sides */
  w(0x01, 0x20);
  sine(0, 0);
  w(0xC0, 0x00);
  keyOn(0, 0, A4);
  ticks(25);
  keyOff(0, 0, A4);
  ticks(12);

  drums();
  ticks(5);

  /* OPL3: stereo, from the second bank's register $105 */
  w(0x105, 0x01);
  sine(0, 0);
  w(0xC0, 0x10); /* left only */
  keyOn(0, 0, A4);
  ticks(25);
  keyOff(0, 0, A4);
  sine(0x100, 0); /* channel 9, in the second bank */
  w(0x1C0, 0x20); /* right only */
  keyOn(0x100, 0, E5);
  ticks(25);
  keyOff(0x100, 0, E5);
  ticks(15);

  say("SBTEST: levels moved ");
  sayDec(seqMoves);
  say(" times; max level ");
  sayDec(maxLevel);
  say(", channel 0 ");
  sayDec(maxChan0);
  say("\r\nSBTEST: max bass ");
  sayDec(maxBass);
  say(", treble ");
  sayDec(maxTreble);
  say(", beat ");
  sayDec(maxBeat);
  say("\r\n");
  check(seqMoves > 100, "the levels follow what is playing");
  check(maxLevel > 100 && maxChan0 > 150, "and show the notes");
  check(maxBeat > 100, "and the bass drum as a beat");

  adlib_close();
  sayRp("SBTEST");
  check(SB_HDR(SOUND_HDR_LATE) < 4, "no write was played after its time");

  /* The DMA's lower rates */
  check(adlib_open_as(ADLIB_OUT_DMA, 12000) == 12517,
        "the DMA at 12 kHz plays at 12,517 Hz");
  note(A4);
  {
    static int8_t buf[16];
    for (i = 0; i < 16; i++) buf[i] = 1;
    check(adlib_read(buf, 16) == 0 && buf[0] == 0 && buf[15] == 0,
          "adlib_read gives silence for the DMA output");
  }
  adlib_close();
  for (i = 0; i < 10; i++) Vsync();
  check(adlib_open_as(ADLIB_OUT_DMA, 6000) ==
            ((cookie(0x5F4D4348L) >> 16) == 3 ? 12517 : 6258), /* _MCH */
        "and at 6 kHz, 6,258 Hz (12,517 on a Falcon, which has no 6,258)");
  note(A4);
  adlib_close();
  for (i = 0; i < 10; i++) Vsync();

  /* The mix, through our own mixer, as a game starts it: the music on
   * the DMA, then the game's mixer takes the DMA, and the music moves
   * into it, the note held across */
  check(adlib_open_as(ADLIB_OUT_DMA, MIX_HZ) == MIX_HZ, "the DMA again");
  sine(0, 0);
  w(0xC0, 0x00);
  keyOn(0, 0, E5);
  ticks(15);
  (void)Supexec(mixStart);
  check(mixSlot != 0, "a VBL slot for the mixer");
  check(adlib_open_as(ADLIB_OUT_MIX, MIX_HZ) == MIX_HZ,
        "the music moves into the mixer, at its rate");
  ticks(25);
  keyOff(0, 0, E5);
  ticks(15);
  (void)Supexec(mixStop);
  adlib_close();
  say("SBTEST: the mixer read ");
  sayDec(mixAsked);
  say(" frames, ");
  sayDec(mixGot);
  say(" of them the OPL's\r\n");
  /* all but the start's, while the hook moves the music and the RP
   * renders the first of the mix */
  check(mixAsked > MIX_HZ / 2 && mixGot > mixAsked * 7 / 10,
        "adlib_read keeps up with the mixer");

  /* General MIDI, as a PC game's driver sends it to an MPU-401: the
   * reset and UART mode commands, each acknowledged, then the bytes */
  check(adlib_has_midi(), "the resident plays MIDI");
  mpu401_outb(0x331, 0xFF);
  s1 = mpu401_inb(0x331);
  s2 = mpu401_inb(0x330);
  mpu401_outb(0x331, 0x3F);
  check((s1 & 0xC0) == 0 && s2 == 0xFE && mpu401_inb(0x330) == 0xFE &&
            (mpu401_inb(0x331) & 0xC0) == 0x80,
        "MPU-401 detection finds it");
  if (adlib_has_midi() && adlib_open() >= 0) {
    MPU(0xC0, 80); /* a square lead: it starts and stops at once */
    MPU(0x90, 69, 100); /* A4 */
    ticks(25);
    MPU(69, 0); /* running status, velocity 0: off */
    ticks(15);
    MPU(0xB0, 10, 0, 0x90, 69, 100); /* pan hard left, A4 */
    ticks(25);
    MPU(0x80, 69, 0);
    ticks(15);
    MPU(0x99, 36, 127); /* a bass drum, channel 10 */
    ticks(25);
    MPU(0x89, 36, 0);
    ticks(15);
    adlib_close();
  }

  /* What each output costs: for the DMA, the hook copying what the DMA
   * has played from the RP's ring into RAM; for the mix, the hook and
   * our mixer's reads. Silent: the copies are the same whatever they
   * hold. */
  {
    static const long rates[3] = {25033, 12517, 6258};
    static const char *const names[3] = {"the DMA output at 25 kHz",
                                         "the DMA output at 12.5 kHz",
                                         "the DMA output at 6.25 kHz"};
    long idle = bench(), busy;

    say("SBTEST: idle, ");
    sayDec(idle);
    say(" loops in a second\r\n");
    for (i = 0; i < 3; i++) {
      int j;
      if (adlib_open_as(ADLIB_OUT_DMA, rates[i]) < 0) continue;
      for (j = 0; j < 10; j++) Vsync(); /* the DMA under way */
      busy = bench();
      adlib_close();
      sayCost("SBTEST", names[i], idle, busy);
      for (j = 0; j < 5; j++) Vsync();
    }
    if (adlib_open_as(ADLIB_OUT_MIX, MIX_HZ) == MIX_HZ) {
      (void)Supexec(mixStart);
      for (i = 0; i < 10; i++) Vsync();
      busy = bench();
      (void)Supexec(mixStop);
      adlib_close();
      sayCost("SBTEST", "the mix at 12.5 kHz, read from the VBL", idle,
              busy);
    }
  }

  say("SBTEST-DONE ");
  sayDec(failures);
  say("\r\n");
  screenEnd();
  return failures;
}
