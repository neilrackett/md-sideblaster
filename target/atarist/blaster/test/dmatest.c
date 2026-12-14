/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: dmatest.c
 * Description: Functional test and bench for STE DMA sound, real or
 * emulated.
 *
 * Runs from AUTO after BLASTER.PRG on a plain ST, or on its own on an
 * STE as the reference: every test has to pass on both. It prints one
 * line per test, PASS or FAIL, then BENCH lines, then
 * "DMATEST-DONE <failures>" for the Hatari harness to wait for.
 *
 * Register accesses are plain assignments and reads, never |= or &=,
 * which would compile to read-modify-write forms the emulator does not
 * decode. dmatest_s.S covers the forms it does.
 */

#include <mint/osbind.h>
#include <stdint.h>

#include "../src/blaster_emu.h"

#define DMA_CTRL (*(volatile uint8_t *)0xFFFF8901)
#define DMA_START_H (*(volatile uint8_t *)0xFFFF8903)
#define DMA_START_M (*(volatile uint8_t *)0xFFFF8905)
#define DMA_START_L (*(volatile uint8_t *)0xFFFF8907)
#define DMA_CNT_H (*(volatile uint8_t *)0xFFFF8909)
#define DMA_CNT_M (*(volatile uint8_t *)0xFFFF890B)
#define DMA_CNT_L (*(volatile uint8_t *)0xFFFF890D)
#define DMA_END_H (*(volatile uint8_t *)0xFFFF890F)
#define DMA_END_M (*(volatile uint8_t *)0xFFFF8911)
#define DMA_END_L (*(volatile uint8_t *)0xFFFF8913)
#define DMA_MODE (*(volatile uint8_t *)0xFFFF8921)
#define MW_DATA (*(volatile uint16_t *)0xFFFF8922)
#define MW_MASK (*(volatile uint16_t *)0xFFFF8924)

#define MFP ((volatile uint8_t *)0xFFFFFA00)
#define HZ200 (*(volatile uint32_t *)0x4BA)
#define P_COOKIES (*(uint32_t *volatile *)0x5A0)
#define VEC_TIMER_A (*(volatile uint32_t *)0x134)

#define MODE_MONO 0x80

/* dmatest_s.S */
extern long dmatest_forms(void);
extern long dmatest_tryUnsupported(void);
extern void dmatest_recover(void);
extern void dmatest_taHandler(void);
extern long dmatest_spin(long ticks);
extern long dmatest_writes(long n);
extern long dmatest_reads(long n);
extern long dmatest_bareFaults(long n);

volatile long taCount;

static const long rates[4] = {6258, 12517, 25033, 50066};

/* 0.5 s of the fastest stereo, and then some */
static uint8_t buf[51200] __attribute__((aligned(2)));

static struct blaster_api *api;
static int failures;

/* ------------------------------------------------------------------ */

static void say(const char *s) { (void)Cconws(s); }

static void sayDec(long v) {
  char b[12];
  int i = 11;

  b[i] = 0;
  if (v < 0) {
    say("-");
    v = -v;
  }
  do {
    b[--i] = (char)('0' + v % 10);
    v /= 10;
  } while (v);
  say(b + i);
}

static void sayHex(uint32_t v, int digits) {
  char b[9];
  int i;

  for (i = digits - 1; i >= 0; i--) {
    b[i] = "0123456789ABCDEF"[v & 15];
    v >>= 4;
  }
  b[digits] = 0;
  say(b);
}

static void pass(const char *name) {
  say("PASS ");
  say(name);
  say("\r\n");
}

static void fail(const char *name, const char *why, long a, long b) {
  failures++;
  say("FAIL ");
  say(name);
  say(": ");
  say(why);
  say(" (");
  sayDec(a);
  say(", ");
  sayDec(b);
  say(")\r\n");
}

static uint32_t *cookie(uint32_t id) {
  uint32_t *c = P_COOKIES;

  if (!c) return 0;
  for (; c[0]; c += 2)
    if (c[0] == id) return &c[1];
  return 0;
}

/* Start on a tick edge, so a measured time is off by a tick at most. */
static uint32_t tickEdge(void) {
  uint32_t t = HZ200;
  while (HZ200 == t)
    ;
  return HZ200;
}

static void waitTicks(uint32_t n) {
  uint32_t t = HZ200;
  while (HZ200 - t < n)
    ;
}

/* ------------------------------------------------------------------ */
/* DMA helpers                                                         */
/* ------------------------------------------------------------------ */

static void setFrame(const uint8_t *s, const uint8_t *e) {
  uint32_t a = (uint32_t)s, b = (uint32_t)e;

  DMA_START_H = (uint8_t)(a >> 16);
  DMA_START_M = (uint8_t)(a >> 8);
  DMA_START_L = (uint8_t)a;
  DMA_END_H = (uint8_t)(b >> 16);
  DMA_END_M = (uint8_t)(b >> 8);
  DMA_END_L = (uint8_t)b;
}

/* The counter, read as STDL does: high and middle again, to be sure no
 * carry went through while it was being read. */
static uint32_t counter(void) {
  uint8_t h, m, l, m2, h2;

  do {
    h = DMA_CNT_H;
    m = DMA_CNT_M;
    l = DMA_CNT_L;
    m2 = DMA_CNT_M;
    h2 = DMA_CNT_H;
  } while (h != h2 || m != m2);
  return ((uint32_t)h << 16) | ((uint32_t)m << 8) | l;
}

static int inFrame(uint32_t c, const uint8_t *s, const uint8_t *e) {
  return c >= (uint32_t)s && c <= (uint32_t)e;
}

static long frameBytes(int rate, int mono, long ms) {
  long n = rates[rate] * (mono ? 1 : 2) * ms / 1000;
  return n & ~1L;
}

/* A quiet square wave, so a recording has something in it. */
static void fill(void) {
  unsigned i;
  for (i = 0; i < sizeof buf; i++) buf[i] = (i & 32) ? 0x10 : 0xF0;
}

/* ------------------------------------------------------------------ */
/* Tests                                                               */
/* ------------------------------------------------------------------ */

static void testRegisters(void) {
  const char *name = "registers";
  uint32_t a = (uint32_t)buf, b = (uint32_t)buf + 1000;

  DMA_CTRL = 0;
  setFrame(buf, buf + 1000);
  if (DMA_START_H != (uint8_t)(a >> 16) || DMA_START_M != (uint8_t)(a >> 8) ||
      DMA_START_L != (uint8_t)a)
    return fail(name, "start", DMA_START_M, (uint8_t)(a >> 8));
  if (DMA_END_H != (uint8_t)(b >> 16) || DMA_END_M != (uint8_t)(b >> 8) ||
      DMA_END_L != (uint8_t)b)
    return fail(name, "end", DMA_END_L, (uint8_t)b);

  DMA_START_L = 0x35;
  if (DMA_START_L != 0x34) return fail(name, "start low odd", DMA_START_L, 0x34);
  setFrame(buf, buf + 1000);

  if (counter() != a) return fail(name, "counter stopped", (long)counter(), (long)a);
  if (DMA_CTRL != 0) return fail(name, "control", DMA_CTRL, 0);

  DMA_MODE = 0x81;
  if (DMA_MODE != 0x81) return fail(name, "mode", DMA_MODE, 0x81);
  DMA_MODE = 0xFF;
  if (DMA_MODE != 0x8F) return fail(name, "mode mask", DMA_MODE, 0x8F);
  DMA_MODE = 0;
  pass(name);
}

static void testForms(void) {
  long r = dmatest_forms();
  if (r) return fail("forms", "check", r, 0);
  pass("forms");
}

/* Play once, polling the counter, until the play bit drops. */
static void testSingleShot(int rate, int mono) {
  static char monoName[] = "single-shot rate N mono";
  static char stereoName[] = "single-shot rate N stereo";
  char *name = mono ? monoName : stereoName;
  long bytes = frameBytes(rate, mono, 500), expect, took;
  uint32_t t0, last = (uint32_t)buf, c;

  name[17] = (char)('0' + rate);

  DMA_CTRL = 0;
  DMA_MODE = (uint8_t)(rate | (mono ? MODE_MONO : 0));
  setFrame(buf, buf + bytes);
  t0 = tickEdge();
  DMA_CTRL = 1;
  while (DMA_CTRL & 1) {
    if (HZ200 - t0 > 400) {
      DMA_CTRL = 0;
      return fail(name, "never ended", (long)(HZ200 - t0), 100);
    }
    c = counter();
    if (!(DMA_CTRL & 1)) break; /* the counter reads start once stopped */
    if (!inFrame(c, buf, buf + bytes))
      return DMA_CTRL = 0, fail(name, "counter outside frame", (long)c,
                                (long)(uint32_t)buf);
    if (c < last) return DMA_CTRL = 0, fail(name, "counter went back", (long)c, (long)last);
    last = c;
  }
  took = (long)(HZ200 - t0);
  expect = 100; /* 0.5 s */
  if (took < expect - 4 || took > expect + 4)
    return fail(name, "ticks for 0.5 s", took, expect);
  pass(name);
}

static void testLoop(void) {
  const char *name = "loop";
  long bytes = frameBytes(0, 1, 100);
  uint32_t c;

  DMA_CTRL = 0;
  DMA_MODE = MODE_MONO;
  setFrame(buf, buf + bytes);
  DMA_CTRL = 3;
  waitTicks(70); /* 3.5 frames */
  if (!(DMA_CTRL & 1)) return fail(name, "stopped by itself", DMA_CTRL, 3);
  c = counter();
  DMA_CTRL = 0;
  if (!inFrame(c, buf, buf + bytes))
    return fail(name, "counter outside frame", (long)c, (long)(uint32_t)buf);
  if (DMA_CTRL != 0) return fail(name, "would not stop", DMA_CTRL, 0);
  pass(name);
}

/* Double buffering: a new frame written while one plays takes over at
 * its end, not before. */
static void testLatch(void) {
  const char *name = "latch";
  long bytes = frameBytes(0, 1, 100);
  const uint8_t *a = buf, *b = buf + 2048;
  uint32_t c;

  DMA_CTRL = 0;
  DMA_MODE = MODE_MONO;
  setFrame(a, a + bytes);
  DMA_CTRL = 3;
  waitTicks(2);
  setFrame(b, b + bytes);
  c = counter();
  if (!inFrame(c, a, a + bytes))
    return DMA_CTRL = 0, fail(name, "switched early", (long)c, (long)(uint32_t)a);
  waitTicks(30); /* past the end of the first frame */
  c = counter();
  if (!inFrame(c, b, b + bytes))
    return DMA_CTRL = 0, fail(name, "did not switch", (long)c, (long)(uint32_t)b);
  waitTicks(40); /* and it loops in the new one */
  c = counter();
  DMA_CTRL = 0;
  if (!inFrame(c, b, b + bytes))
    return fail(name, "did not stay", (long)c, (long)(uint32_t)b);
  pass(name);
}

static void timerAStop(void) {
  MFP[0x19] = 0; /* TACR */
}

static void timerAStart(uint8_t tadr) {
  MFP[0x19] = 0;
  MFP[0x1F] = tadr;
  MFP[0x19] = 8; /* event count */
}

/* Timer A in event count mode counts frame ends, as on an STE. */
static void testTimerA(void) {
  const char *name = "timer-a";
  long bytes = frameBytes(0, 1, 50);
  uint32_t oldVec = VEC_TIMER_A;
  uint8_t aer = MFP[0x03], iera = MFP[0x07], imra = MFP[0x13];
  long n, before;

  DMA_CTRL = 0;
  DMA_MODE = MODE_MONO;
  setFrame(buf, buf + bytes);

  VEC_TIMER_A = (uint32_t)dmatest_taHandler;
  MFP[0x03] = aer & 0xEF; /* count the falling edge: frame end */
  timerAStart(1);
  MFP[0x07] = iera | 0x20;
  MFP[0x13] = imra | 0x20;

  DMA_CTRL = 3;
  tickEdge();
  taCount = 0;
  waitTicks(100); /* 0.5 s: 10 frames */
  n = taCount;
  if (n < 9 || n > 11) {
    fail(name, "every frame", n, 10);
    goto out;
  }

  timerAStart(3);
  tickEdge();
  taCount = 0;
  waitTicks(120); /* 0.6 s: 12 frames, every third */
  n = taCount;
  if (n < 3 || n > 5) {
    fail(name, "every third frame", n, 4);
    goto out;
  }

  /* masked, it waits; unmasked, the one pending event arrives at once */
  timerAStart(1);
  MFP[0x13] = imra & 0xDF;
  waitTicks(2);
  before = taCount;
  waitTicks(60);
  if (taCount != before) {
    fail(name, "fired while masked", taCount - before, 0);
    goto out;
  }
  /* An MFP delivers it at once, the emulator at its next Timer D tick
   * (160us): wait for it, but nowhere near the next frame end (50ms). */
  tickEdge();
  MFP[0x13] = imra | 0x20;
  for (n = 0; taCount == before && n < 1000; n++)
    ;
  n = taCount;
  if (n != before + 1) {
    fail(name, "pending on unmask", n - before, 1);
    goto out;
  }
  pass(name);

out:
  DMA_CTRL = 0;
  timerAStop();
  MFP[0x13] = imra;
  MFP[0x07] = iera;
  MFP[0x03] = aer;
  VEC_TIMER_A = oldVec;
}

/* Send one command and wait for it, as STE code does. 0 if the mask did
 * not rotate and come back. */
static int microwire(uint16_t cmd, uint16_t *mask) {
  int i, changed = 0;
  uint16_t m = 0;

  MW_MASK = 0x07FF;
  MW_DATA = cmd;
  for (i = 0; i < 1000; i++) {
    m = MW_MASK;
    if (m != 0x07FF)
      changed = 1;
    else if (changed)
      break;
  }
  *mask = m;
  return changed && m == 0x07FF;
}

/* The mask rotates while the command shifts out, then reads back. Then
 * 0.3 s at 0 dB and 0.3 s at -12 dB, for a recording to show the drop. */
static void testMicrowire(void) {
  const char *name = "microwire";
  long bytes = frameBytes(0, 1, 300);
  uint16_t m;

  if (!microwire(0x04E8, &m)) /* master 0 dB */
    return fail(name, "mask did not rotate and come back", m, 0x07FF);
  if (MW_DATA != 0) return fail(name, "data not shifted out", MW_DATA, 0);
  if (api && api->stats->lastMw != 0x04E8)
    return fail(name, "not seen by the emulator", api->stats->lastMw, 0x04E8);

  DMA_CTRL = 0;
  DMA_MODE = MODE_MONO;
  setFrame(buf, buf + bytes);
  DMA_CTRL = 3;
  waitTicks(60);
  microwire(0x04E2, &m); /* master -12 dB */
  waitTicks(60);
  DMA_CTRL = 0;
  microwire(0x04E8, &m);
  pass(name);
}

/* A form the decoder does not know is logged and passed on. */
static void testUnsupported(void) {
  const char *name = "unsupported";
  uint32_t *p = *(uint32_t *volatile *)0x8;
  uint32_t old;
  uint16_t before;
  long r;

  if (p[-3] != 0x58425241UL || p[-2] != BLASTER_ID)
    return fail(name, "SBLA is not first on the bus error vector", (long)p[-2], 0);

  before = api->log->count;
  old = p[-1];
  p[-1] = (uint32_t)dmatest_recover;
  r = dmatest_tryUnsupported();
  p[-1] = old;

  if (r != 1) return fail(name, "not passed on", r, 1);
  if (api->log->count != (uint16_t)(before + 1))
    return fail(name, "not logged", api->log->count, before + 1);
  if (api->log->ent[before % BLASTER_LOG_SIZE].addr != 0xFF8905)
    return fail(name, "logged address",
                (long)api->log->ent[before % BLASTER_LOG_SIZE].addr, 0xFF8905);
  pass(name);
}

/* What it costs: the CPU the replay takes at each rate, and what one
 * register access takes. */
static void bench(void) {
  long idle, busy, t;
  int rate, mono;

  DMA_CTRL = 0;
  idle = dmatest_spin(40);

  for (mono = 1; mono >= 0; mono--) {
    for (rate = 0; rate < 4; rate++) {
      long bytes = frameBytes(rate, mono, 100);
      DMA_MODE = (uint8_t)(rate | (mono ? MODE_MONO : 0));
      setFrame(buf, buf + bytes);
      DMA_CTRL = 3;
      busy = dmatest_spin(40);
      DMA_CTRL = 0;
      say("BENCH replay ");
      sayDec(rates[rate]);
      say(mono ? " mono: " : " stereo: ");
      sayDec((idle - busy) * 1000 / idle);
      say(" per mille of the CPU\r\n");
    }
  }

  /* ticks are 5 ms, 40000 cycles at 8 MHz */
  t = dmatest_writes(2000);
  say("BENCH register write: ");
  sayDec(t * 40000 / 2000);
  say(" cycles\r\n");
  t = dmatest_reads(2000);
  say("BENCH counter read: ");
  sayDec(t * 40000 / 2000);
  say(" cycles\r\n");
  if (api) {
    t = dmatest_bareFaults(2000);
    say("BENCH bare bus error, for comparison: ");
    sayDec(t * 40000 / 2000);
    say(" cycles\r\n");
  }
}

static long run(void) {
  uint32_t *snd = cookie(0x5F534E44UL);
  uint32_t *mch = cookie(0x5F4D4348UL);
  uint32_t *sbla = cookie(BLASTER_ID);
  int rate;

  api = sbla ? (struct blaster_api *)*sbla : 0;

  say("DMATEST: _MCH ");
  if (mch) sayHex(*mch, 8); else say("none");
  say(", _SND ");
  if (snd) sayHex(*snd, 8); else say("none");
  say(api ? ", emulated\r\n" : ", real hardware\r\n");

  if (!snd || !(*snd & 2)) {
    fail("cookie", "_SND has no DMA sound", snd ? (long)*snd : -1, 2);
    return 0;
  }
  pass("cookie");

  fill();
  testRegisters();
  testForms();
  for (rate = 0; rate < 4; rate++) {
    testSingleShot(rate, 1);
    testSingleShot(rate, 0);
  }
  testLoop();
  testLatch();
  testTimerA();
  testMicrowire();
  if (api) testUnsupported();
  bench();

  if (api) {
    say("INFO handled ");
    sayDec((long)api->stats->handled);
    say(", unsupported ");
    sayDec((long)api->stats->unsupported);
    say(", frame ends ");
    sayDec((long)api->stats->frameEnds);
    say(", Timer A fired ");
    sayDec((long)api->stats->taFired);
    say("\r\n");
  }
  return 0;
}

int main(void) {
  void *ssp = (void *)Super(0L);
  run();
  DMA_CTRL = 0;
  (void)Super(ssp);

  say("DMATEST-DONE ");
  sayDec(failures);
  say("\r\n");
  return failures ? 1 : 0;
}
