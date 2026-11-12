/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: decode_test.c
 * Description: Host tests for the bus error decoder and the DMA sound
 * register model.
 *
 * Each case lays an instruction out in fake memory and builds the
 * bus error frame the 68000 leaves for it, as Hatari's cycle-exact
 * 68000 core does: the PC past the start by L, L-2 or L+2, An stepped or
 * not, and IR sometimes already the next instruction's. Then it checks
 * the decoder finished the instruction: registers, flags, PC and the
 * register model.
 */

#include <stdio.h>
#include <string.h>

#include "../src/backend.h"
#include "../src/blaster.h"
#include "../src/decode.h"
#include "../src/dmaregs.h"

#define CODE 0x1000u
#define SP 0x8000u
#define NOP 0x4E71

#define CCR_C 0x01
#define CCR_V 0x02
#define CCR_Z 0x04
#define CCR_N 0x08

static uint8_t ram[0x10000];
static volatile uint8_t mfpRegs[0x40];
volatile uint8_t *const blaster_mfp = mfpRegs;

static struct berr_ctx ctx;
static int failures, checks;

static unsigned starts, stops, mwCalls;
static uint8_t lastMode;
static uint16_t lastMw;

void backend_init(uint8_t tddr) { (void)tddr; }
void backend_start(void) { starts++; }
void backend_stop(void) { stops++; }
void backend_setMode(uint8_t mode) { lastMode = mode; }
void backend_microwire(uint16_t cmd) {
  mwCalls++;
  lastMw = cmd;
}
void backend_adlibWrite(uint8_t reg, uint8_t val) {
  (void)reg;
  (void)val;
}
uint8_t backend_adlibStatus(void) { return 0; }

static int inWindow(uint32_t a) { return a >= DMA_FIRST && a <= DMA_LAST; }

uint32_t bus_read(uint32_t addr, unsigned size) {
  uint32_t v = 0;
  unsigned i;

  addr &= 0xFFFFFF;
  if (inWindow(addr)) return dmaregs_read(addr, size);
  for (i = 0; i < size; i++) v = (v << 8) | ram[(addr + i) & 0xFFFF];
  return v;
}

void bus_write(uint32_t addr, unsigned size, uint32_t val) {
  unsigned i;

  addr &= 0xFFFFFF;
  if (inWindow(addr)) {
    dmaregs_write(addr, size, val);
    return;
  }
  for (i = 0; i < size; i++)
    ram[(addr + i) & 0xFFFF] = (uint8_t)(val >> (8 * (size - 1 - i)));
}

#define CHECK(name, cond)                                   \
  do {                                                      \
    checks++;                                               \
    if (!(cond)) {                                          \
      failures++;                                           \
      printf("FAIL %s:%d %s: %s\n", __func__, __LINE__, name, #cond); \
    }                                                       \
  } while (0)

static void put16(uint32_t a, uint16_t w) {
  ram[a & 0xFFFF] = (uint8_t)(w >> 8);
  ram[(a + 1) & 0xFFFF] = (uint8_t)w;
}

/* Lay the instruction out at CODE, followed by nops, with nops before it
 * too, so the scan back has nothing real to trip on. */
static void code(const uint16_t *w, unsigned n) {
  unsigned i;

  for (i = 0; i < 16; i++) put16(CODE - 16 + 2 * i, NOP);
  for (i = 0; i < 8; i++) put16(CODE + 2 * i, NOP);
  for (i = 0; i < n; i++) put16(CODE + 2 * i, w[i]);
}

#define CODE_OF(...)                                         \
  do {                                                       \
    static const uint16_t w_[] = {__VA_ARGS__};              \
    code(w_, sizeof w_ / sizeof w_[0]);                      \
  } while (0)

/* The fault as the 68000 reports it. Registers are set by the caller. */
static int fault(int isRead, uint32_t access, uint16_t ir, unsigned pcOff) {
  ctx.ssw = isRead ? 0x15 : 0x05;
  ctx.addr = access;
  ctx.ir = ir;
  ctx.sr = 0x2700;
  ctx.pc = CODE + pcOff;
  return decode_fault(&ctx, SP);
}

static uint8_t reg8(uint32_t a) { return (uint8_t)dmaregs_read(a, 1); }

static void setStart(uint32_t a) {
  dmaregs_write(0xFF8903, 1, a >> 16);
  dmaregs_write(0xFF8905, 1, a >> 8);
  dmaregs_write(0xFF8907, 1, a);
}

static void setEnd(uint32_t a) {
  dmaregs_write(0xFF890F, 1, a >> 16);
  dmaregs_write(0xFF8911, 1, a >> 8);
  dmaregs_write(0xFF8913, 1, a);
}

static void fresh(void) {
  memset(&ctx, 0, sizeof ctx);
  memset(ram, 0, sizeof ram);
  memset((void *)mfpRegs, 0, sizeof mfpRegs);
  memset(&blaster_stats, 0, sizeof blaster_stats);
  memset(&blaster_log, 0, sizeof blaster_log);
  dmaregs_reset();
  starts = stops = mwCalls = 0;
  lastMode = 0;
  lastMw = 0;
  setStart(0x123456);
}

/* move.b d0,$ffff8907.w and friends: abs.w, abs.l and immediates */
static void testAbsolute(void) {
  fresh();
  CODE_OF(0x11C0, 0x8907); /* move.b d0,$ffff8907.w */
  ctx.d[0] = 0x57;
  CHECK("rc", fault(0, 0xFFFF8907, 0x11C0, 4) == 0);
  CHECK("start low, bit 0 masked", reg8(0xFF8907) == 0x56);
  CHECK("pc", ctx.pc == CODE + 4);
  CHECK("flags", (ctx.sr & 0x1F) == 0);
  CHECK("handled", blaster_stats.handled == 1);

  fresh();
  CODE_OF(0x1238, 0x8909); /* move.b $ffff8909.w,d1 */
  ctx.d[1] = 0xAAAAAAAA;
  CHECK("rc", fault(1, 0xFFFF8909, 0x1238, 4) == 0);
  CHECK("counter idle = start", ctx.d[1] == 0xAAAAAA12);

  fresh();
  CODE_OF(0x11FC, 0x0012, 0x8905); /* move.b #$12,$ffff8905.w */
  CHECK("rc", fault(0, 0xFFFF8905, 0x11FC, 6) == 0);
  CHECK("start mid", reg8(0xFF8905) == 0x12);
  CHECK("pc", ctx.pc == CODE + 6);

  fresh();
  CODE_OF(0x13C0, 0x00FF, 0x8905); /* move.b d0,$00ff8905 */
  ctx.d[0] = 0x81;
  CHECK("rc", fault(0, 0x00FF8905, 0x13C0, 6) == 0);
  CHECK("start mid", reg8(0xFF8905) == 0x81);
  CHECK("N", (ctx.sr & CCR_N) != 0);
}

/* The same PC twice uses the cached decode; different code at that PC
 * must not, or it would write the old immediate. */
static void testCache(void) {
  fresh();
  CODE_OF(0x11FC, 0x0012, 0x8905); /* move.b #$12,$ffff8905.w */
  CHECK("rc", fault(0, 0xFFFF8905, 0x11FC, 6) == 0);
  CHECK("first", reg8(0xFF8905) == 0x12);
  setStart(0);
  CHECK("rc", fault(0, 0xFFFF8905, 0x11FC, 6) == 0);
  CHECK("cached", reg8(0xFF8905) == 0x12);

  CODE_OF(0x11FC, 0x0034, 0x8905); /* move.b #$34,$ffff8905.w */
  CHECK("rc", fault(0, 0xFFFF8905, 0x11FC, 6) == 0);
  CHECK("new immediate", reg8(0xFF8905) == 0x34);

  CODE_OF(0x11FC, 0x0056, 0x8907); /* same opcode, other register */
  CHECK("rc", fault(0, 0xFFFF8907, 0x11FC, 6) == 0);
  CHECK("new address", reg8(0xFF8907) == 0x56);
  CHECK("all handled", blaster_stats.handled == 4);
}

/* An extension word equal to the opcode: 31FC 31FC 8904 decodes at both
 * pc-6 and pc-4; only the real start puts the address where it faulted. */
static void testAliasing(void) {
  fresh();
  CODE_OF(0x31FC, 0x31FC, 0x8904); /* move.w #$31fc,$ffff8904.w */
  CHECK("rc", fault(0, 0xFFFF8904, 0x31FC, 6) == 0);
  CHECK("start mid", reg8(0xFF8905) == 0xFC);
  CHECK("pc", ctx.pc == CODE + 6);
}

static void testIndirect(void) {
  fresh();
  CODE_OF(0x1080); /* move.b d0,(a0) */
  ctx.d[0] = 0x33;
  ctx.a[0] = 0xFF8905;
  CHECK("rc", fault(0, 0xFFFF8905, 0x1080, 2) == 0);
  CHECK("start mid", reg8(0xFF8905) == 0x33);
  CHECK("a0", ctx.a[0] == 0xFF8905);

  fresh();
  CODE_OF(0x10C0); /* move.b d0,(a0)+: An put back at the fault */
  ctx.d[0] = 0x44;
  ctx.a[0] = 0xFF8905;
  CHECK("rc", fault(0, 0xFFFF8905, 0x10C0, 2) == 0);
  CHECK("start mid", reg8(0xFF8905) == 0x44);
  CHECK("a0 stepped", ctx.a[0] == 0xFF8906);

  fresh();
  CODE_OF(0x10C0); /* the same after lea $ffff8905.w,a0: all 32 bits kept */
  ctx.a[0] = 0xFFFF8905;
  CHECK("rc", fault(0, 0xFFFF8905, 0x10C0, 2) == 0);
  CHECK("a0 sign-extended", ctx.a[0] == 0xFFFF8906);

  fresh();
  CODE_OF(0x1100); /* move.b d0,-(a0): An stays stepped, IR is the next op */
  ctx.d[0] = 0x55;
  ctx.a[0] = 0xFF8905;
  CHECK("rc", fault(0, 0xFFFF8905, NOP, 4) == 0);
  CHECK("start mid", reg8(0xFF8905) == 0x55);
  CHECK("a0", ctx.a[0] == 0xFF8905);
  CHECK("pc", ctx.pc == CODE + 2);

  fresh();
  CODE_OF(0x2100); /* move.l d0,-(a0): low word first, An put back */
  ctx.d[0] = 0x00AB00CD;
  ctx.a[0] = 0xFF8906;
  CHECK("rc", fault(0, 0xFFFF8904, 0x2100, 4) == 0);
  CHECK("start high, masked to 4 MB", reg8(0xFF8903) == 0x2B);
  CHECK("start mid", reg8(0xFF8905) == 0xCD);
  CHECK("a0", ctx.a[0] == 0xFF8902);
  CHECK("pc", ctx.pc == CODE + 2);

  fresh();
  CODE_OF(0x1140, 0x0005); /* move.b d0,5(a0) */
  ctx.d[0] = 0x66;
  ctx.a[0] = 0xFF8900;
  CHECK("rc", fault(0, 0xFFFF8905, 0x1140, 4) == 0);
  CHECK("start mid", reg8(0xFF8905) == 0x66);
}

static void testReads(void) {
  fresh();
  CODE_OF(0x3018); /* move.w (a0)+,d0: a word read has already stepped */
  ctx.a[0] = 0xFF8906;
  CHECK("rc", fault(1, 0xFFFF8904, 0x3018, 2) == 0);
  CHECK("d0, the byte between reads $FF", (ctx.d[0] & 0xFFFF) == 0xFF34);
  CHECK("a0", ctx.a[0] == 0xFF8906);

  fresh();
  CODE_OF(0x1018); /* move.b (a0)+,d0: a byte read has not */
  ctx.a[0] = 0xFF8905;
  CHECK("rc", fault(1, 0xFFFF8905, 0x1018, 2) == 0);
  CHECK("d0", (ctx.d[0] & 0xFF) == 0x34);
  CHECK("a0", ctx.a[0] == 0xFF8906);

  fresh();
  CODE_OF(0x2018); /* move.l (a0)+,d0 */
  ctx.a[0] = 0xFF8902;
  CHECK("rc", fault(1, 0xFFFF8902, 0x2018, 2) == 0);
  CHECK("d0", ctx.d[0] == 0xFF12FF34);
  CHECK("a0", ctx.a[0] == 0xFF8906);

  fresh();
  CODE_OF(0x1020); /* move.b -(a0),d0: stepped, PC at L+2 */
  ctx.a[0] = 0xFF8905;
  CHECK("rc", fault(1, 0xFFFF8905, 0x1020, 4) == 0);
  CHECK("d0", (ctx.d[0] & 0xFF) == 0x34);
  CHECK("a0", ctx.a[0] == 0xFF8905);
  CHECK("pc", ctx.pc == CODE + 2);

  fresh();
  CODE_OF(0x2020); /* move.l -(a0),d0 */
  ctx.a[0] = 0xFF8902;
  CHECK("rc", fault(1, 0xFFFF8902, 0x2020, 2) == 0);
  CHECK("d0", ctx.d[0] == 0xFF12FF34);
  CHECK("a0", ctx.a[0] == 0xFF8902);

  fresh();
  CODE_OF(0x1028, 0x0005); /* move.b 5(a0),d0: PC at L-2 */
  ctx.a[0] = 0xFF8900;
  CHECK("rc", fault(1, 0xFFFF8905, 0x1028, 2) == 0);
  CHECK("d0", (ctx.d[0] & 0xFF) == 0x34);
  CHECK("pc", ctx.pc == CODE + 4);
}

/* Memory to the window: the source (An)+ / -(An) was already stepped. */
static void testMemoryToIo(void) {
  fresh();
  CODE_OF(0x11D9, 0x8905); /* move.b (a1)+,$ffff8905.w */
  ram[0x2000] = 0x77;
  ctx.a[1] = 0x2001;
  CHECK("rc", fault(0, 0xFFFF8905, 0x11D9, 4) == 0);
  CHECK("start mid", reg8(0xFF8905) == 0x77);
  CHECK("a1 not stepped twice", ctx.a[1] == 0x2001);

  fresh();
  CODE_OF(0x31E1, 0x8904); /* move.w -(a1),$ffff8904.w */
  ram[0x2000] = 0x12;
  ram[0x2001] = 0x99;
  ctx.a[1] = 0x2000;
  CHECK("rc", fault(0, 0xFFFF8904, 0x31E1, 4) == 0);
  CHECK("start mid", reg8(0xFF8905) == 0x99);
  CHECK("a1", ctx.a[1] == 0x2000);

  fresh();
  CODE_OF(0x12F8, 0x8905); /* move.b $ffff8905.w,(a1)+: dest untouched */
  ctx.a[1] = 0x2100;
  CHECK("rc", fault(1, 0xFFFF8905, 0x12F8, 4) == 0);
  CHECK("memory", ram[0x2100] == 0x34);
  CHECK("a1", ctx.a[1] == 0x2101);
}

static void testMovep(void) {
  fresh();
  CODE_OF(0x01C8, 0x0001); /* movep.l d0,1(a0) */
  ctx.d[0] = 0x00ABCDEF;
  ctx.a[0] = 0xFF8900;
  CHECK("rc", fault(0, 0xFFFF8901, 0x01C8, 2) == 0);
  CHECK("control", reg8(0xFF8901) == 0);
  CHECK("start", reg8(0xFF8903) == 0x2B && reg8(0xFF8905) == 0xCD &&
                     reg8(0xFF8907) == 0xEE);
  CHECK("not started", starts == 0);
  CHECK("pc", ctx.pc == CODE + 4);

  fresh();
  CODE_OF(0x0348, 0x0003); /* movep.l 3(a0),d1 */
  ctx.a[0] = 0xFF8900;
  CHECK("rc", fault(1, 0xFFFF8903, 0x0348, 2) == 0);
  CHECK("d1", ctx.d[1] == 0x12345612);

  fresh();
  CODE_OF(0x0188, 0x0003); /* movep.w d0,3(a0) */
  ctx.d[0] = 0x2B3C;
  ctx.a[0] = 0xFF8900;
  CHECK("rc", fault(0, 0xFFFF8903, 0x0188, 2) == 0);
  CHECK("start", reg8(0xFF8903) == 0x2B && reg8(0xFF8905) == 0x3C);
}

static void testBits(void) {
  fresh();
  setStart(0x003C00);
  CODE_OF(0x08F8, 0x0001, 0x8905); /* bset #1,$ffff8905.w */
  CHECK("rc", fault(1, 0xFFFF8905, 0x08F8, 6) == 0);
  CHECK("set", reg8(0xFF8905) == 0x3E);
  CHECK("Z: was clear", (ctx.sr & CCR_Z) != 0);

  CODE_OF(0x08B8, 0x0001, 0x8905); /* bclr #1,$ffff8905.w */
  CHECK("rc", fault(1, 0xFFFF8905, 0x08B8, 6) == 0);
  CHECK("cleared", reg8(0xFF8905) == 0x3C);
  CHECK("Z: was set", (ctx.sr & CCR_Z) == 0);

  CODE_OF(0x0838, 0x0002, 0x8905); /* btst #2,$ffff8905.w */
  CHECK("rc", fault(1, 0xFFFF8905, 0x0838, 6) == 0);
  CHECK("unchanged", reg8(0xFF8905) == 0x3C);
  CHECK("Z", (ctx.sr & CCR_Z) == 0);

  CODE_OF(0x03F8, 0x8905); /* bset d1,$ffff8905.w */
  ctx.d[1] = 8; /* bit numbers are modulo 8 in memory */
  CHECK("rc", fault(1, 0xFFFF8905, 0x03F8, 4) == 0);
  CHECK("set", reg8(0xFF8905) == 0x3D);
  CHECK("Z", (ctx.sr & CCR_Z) != 0);
}

static void testCompare(void) {
  fresh();
  setStart(0x003D00);
  CODE_OF(0xB038, 0x8905); /* cmp.b $ffff8905.w,d0 */
  ctx.d[0] = 0x3D;
  CHECK("rc", fault(1, 0xFFFF8905, 0xB038, 4) == 0);
  CHECK("equal", (ctx.sr & 0x0F) == CCR_Z);
  ctx.d[0] = 0x10;
  CHECK("rc", fault(1, 0xFFFF8905, 0xB038, 4) == 0);
  CHECK("lower", (ctx.sr & 0x0F) == (CCR_N | CCR_C));

  dmaregs_write(0xFF8924, 2, 0x07FF);
  CODE_OF(0x0C78, 0x07FF, 0x8924); /* cmpi.w #$7ff,$ffff8924.w */
  CHECK("rc", fault(1, 0xFFFF8924, 0x0C78, 6) == 0);
  CHECK("equal", (ctx.sr & CCR_Z) != 0);

  setStart(0x008000);
  CODE_OF(0x4A38, 0x8905); /* tst.b $ffff8905.w */
  CHECK("rc", fault(1, 0xFFFF8905, 0x4A38, 4) == 0);
  CHECK("N", (ctx.sr & 0x0F) == CCR_N);
}

static void testClear(void) {
  fresh();
  setStart(0x010000);
  setEnd(0x010100);
  dmaregs_write(0xFF8901, 1, 1);
  CHECK("started", starts == 1 && reg8(0xFF8901) == 1);

  CODE_OF(0x4238, 0x8901); /* clr.b $ffff8901.w: the 68000 reads first */
  CHECK("rc", fault(1, 0xFFFF8901, 0x4238, 4) == 0);
  CHECK("stopped", stops == 1 && reg8(0xFF8901) == 0);
  CHECK("Z", (ctx.sr & 0x0F) == CCR_Z);

  dmaregs_write(0xFF8901, 1, 1);
  CODE_OF(0x4220); /* clr.b -(a0): stepped already, PC at L+2 */
  ctx.a[0] = 0xFF8901;
  CHECK("rc", fault(1, 0xFFFF8901, 0x4220, 4) == 0);
  CHECK("stopped", stops == 2);
  CHECK("a0", ctx.a[0] == 0xFF8901);
  CHECK("pc", ctx.pc == CODE + 2);
}

static void testMicrowire(void) {
  int i, changed = 0;
  uint16_t w = 0;

  fresh();
  CODE_OF(0x31FC, 0x07FF, 0x8924); /* move.w #$7ff,$ffff8924.w */
  CHECK("rc", fault(0, 0xFFFF8924, 0x31FC, 6) == 0);
  CODE_OF(0x31FC, 0x04E8, 0x8922); /* move.w #$4e8,$ffff8922.w */
  CHECK("rc", fault(0, 0xFFFF8922, 0x31FC, 6) == 0);
  CHECK("sent", mwCalls == 1 && lastMw == 0x0E8);
  CHECK("stats", blaster_stats.lastMw == 0x04E8);

  CODE_OF(0x3038, 0x8924); /* move.w $ffff8924.w,d0 */
  for (i = 0; i < 16; i++) {
    CHECK("rc", fault(1, 0xFFFF8924, 0x3038, 4) == 0);
    w = (uint16_t)ctx.d[0];
    if (i < 15 && w != 0x07FF) changed++;
  }
  CHECK("rotating while shifting", changed == 15);
  CHECK("mask back", w == 0x07FF);
  CHECK("data shifted out", dmaregs_read(0xFF8922, 2) == 0);

  /* a mask with no valid command sends nothing */
  dmaregs_write(0xFF8924, 2, 0x00FF);
  dmaregs_write(0xFF8922, 2, 0x04E8);
  CHECK("nothing sent", mwCalls == 1);
}

static void testUnsupported(void) {
  fresh();
  CODE_OF(0x1180, 0x1000); /* move.b d0,0(a0,d1.w) */
  ctx.a[0] = 0xFF8900;
  ctx.d[1] = 5;
  CHECK("chained", fault(0, 0xFFFF8905, 0x1180, 4) != 0);
  CHECK("logged", blaster_log.count == 1 && blaster_stats.unsupported == 1);
  CHECK("entry", blaster_log.ent[0].addr == 0xFF8905 &&
                     blaster_log.ent[0].ir == 0x1180 &&
                     blaster_log.ent[0].pc == CODE + 4);
  CHECK("ctx untouched", ctx.pc == CODE + 4);

  fresh();
  CODE_OF(0x11C0, 0x8907);
  ctx.ssw = 0x01; /* user data: faults on an STE too */
  ctx.addr = 0xFFFF8907;
  ctx.ir = 0x11C0;
  ctx.pc = CODE + 4;
  CHECK("user mode chained", decode_fault(&ctx, SP) != 0);
}

static void testPlayback(void) {
  fresh();
  setStart(0x010000);
  setEnd(0x010100);
  dmaregs_write(0xFF8921, 1, 0xFF);
  CHECK("mode masked", reg8(0xFF8921) == 0x8F && lastMode == 0x8F);

  dmaregs_write(0xFF8901, 1, 3);
  CHECK("started", starts == 1 && replay.pos == 0x010000 &&
                       replay.curEnd == 0x010100);
  replay.pos = 0x010080;
  CHECK("counter", reg8(0xFF8909) == 0x01 && reg8(0xFF890B) == 0x00 &&
                       reg8(0xFF890D) == 0x80);

  /* latched: a new frame waits for the loop */
  setStart(0x020000);
  setEnd(0x020200);
  CHECK("still old frame", replay.pos == 0x010080 && replay.curEnd == 0x010100);
  dmaregs_frameEnd();
  CHECK("new frame", replay.pos == 0x020000 && replay.curEnd == 0x020200);
  CHECK("frame ends", blaster_stats.frameEnds == 1);

  /* Timer A: event count mode, every second frame end */
  mfpRegs[MFP_TACR] = 0x08;
  mfpRegs[MFP_TADR] = 2;
  mfpRegs[MFP_IERA] = 0x20;
  dmaregs_frameEnd();
  CHECK("not yet", !replay.taPending);
  dmaregs_frameEnd();
  CHECK("due", replay.taPending);
  replay.taPending = 0;
  dmaregs_frameEnd();
  dmaregs_frameEnd();
  CHECK("due again", replay.taPending);
  replay.taPending = 0;

  /* TADR set to something else: the count restarts from it */
  mfpRegs[MFP_TADR] = 1;
  dmaregs_frameEnd();
  CHECK("every frame", replay.taPending);
  replay.taPending = 0;

  /* IERA off: the event is lost, as in the MFP */
  mfpRegs[MFP_IERA] = 0;
  dmaregs_frameEnd();
  CHECK("dropped", !replay.taPending && blaster_stats.taDropped == 1);
  mfpRegs[MFP_IERA] = 0x20;

  /* loop off: the frame end stops it, and counts (falling edge) */
  dmaregs_write(0xFF8901, 1, 1);
  dmaregs_frameEnd();
  CHECK("stopped", stops == 1 && reg8(0xFF8901) == 0 && replay.taPending);
  CHECK("counter = start when stopped", reg8(0xFF890B) == 0x00 &&
                                            reg8(0xFF8909) == 0x02);
  replay.taPending = 0;

  /* AER set: the rising edge counts, at the start */
  mfpRegs[MFP_AER] = 0x10;
  dmaregs_write(0xFF8901, 1, 1);
  CHECK("rising edge at start", replay.taPending);
  replay.taPending = 0;
  dmaregs_write(0xFF8901, 1, 0);
  CHECK("no falling edge", !replay.taPending);

  /* start == end with loop off does not start */
  setEnd(0x020000);
  dmaregs_write(0xFF8901, 1, 1);
  CHECK("empty frame", reg8(0xFF8901) == 0 && starts == 2);
}

int main(void) {
  testAbsolute();
  testCache();
  testAliasing();
  testIndirect();
  testReads();
  testMemoryToIo();
  testMovep();
  testBits();
  testCompare();
  testClear();
  testMicrowire();
  testUnsupported();
  testPlayback();

  printf("decode_test: %d checks, %d failures\n", checks, failures);
  return failures ? 1 : 0;
}
