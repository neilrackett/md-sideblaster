/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: sbtest.c
 * Description: MD/SideBlaster's OPL, from the ST: detection, the timed
 * register stream, the OPL3's second bank and stereo, rhythm mode, the
 * visualiser levels, and a program that ends without closing.
 *
 * For an STE, Mega STE, TT or Falcon with the Multi-device running
 * MD/SideBlaster: run it from AUTO, after SBEXIT.PRG if that is there.
 * It prints PASS or FAIL lines and then "SBTEST-DONE <failures>". What
 * it plays, which emu/sbtest.py checks in a recording, is:
 *
 *   0.0 s  silence while SBEXIT's leftovers are checked
 *   then   A4 (440 Hz) for 0.5 s, OPL2, both sides; 0.25 s rest
 *          a bar of drums in rhythm mode (bass, snare, hi-hat), 1 s
 *          OPL3: A4 on the left only, 0.5 s, then E5 (659 Hz) on the
 *          right only, 0.5 s; 0.3 s of silence
 *
 * Each step is timed with adlibDelay, a VBL (20 ms) at a time, as a
 * music driver would.
 */

#include "sbtest.h"

#define DMA_CTRL (*(volatile uint8_t *)0xFFFF8901UL)

static uint8_t dmaCtrl;

static long readDma(void) {
  dmaCtrl = DMA_CTRL;
  return 0;
}

int main(void) {
  long s1, s2;
  int i;

  api = (const struct blaster_api *)cookie(BLASTER_ID);
  if (!api || api->version < 3 || !(api->flags & BLASTER_FLAG_OPL3) ||
      !api->adlibOpen || !api->adlibOut || !api->levels) {
    say("SBTEST: no MD/SideBlaster OPL3 (SBLA version 3)\r\n");
    say("SBTEST-DONE 1\r\n");
    return 1;
  }
  check(SB_HEADER[SOUND_HDR_MAGIC] == SOUND_MAGIC, "the RP's sound header is there");

  /* SBEXIT, before us in AUTO, opened the device and ended without
   * closing it: by now the DMA should be stopped. */
  for (i = 0; i < 10; i++) Vsync();
  (void)Supexec(readDma);
  check((dmaCtrl & 1) == 0, "a program that ends without closing is closed");

  /* AdLib detection, as the games do it, through the port shim. */
  api->adlibOut(0x388, 4);
  api->adlibOut(0x389, 0x60);
  api->adlibOut(0x388, 4);
  api->adlibOut(0x389, 0x80);
  s1 = api->adlibIn(0x388);
  api->adlibOut(0x388, 2);
  api->adlibOut(0x389, 0xFF);
  api->adlibOut(0x388, 4);
  api->adlibOut(0x389, 0x21);
  s2 = api->adlibIn(0x388);
  api->adlibOut(0x388, 4);
  api->adlibOut(0x389, 0x60);
  api->adlibOut(0x388, 4);
  api->adlibOut(0x389, 0x80);
  check((s1 & 0xE0) == 0 && (s2 & 0xE0) == 0xC0, "AdLib detection finds it");
  check((s2 & 0x06) == 0, "and the status says OPL3");
  check(api->adlibStatus() == 0, "an IRQ reset clears the status");

  if (api->adlibOpen() != 0) {
    check(0, "open");
    say("SBTEST-DONE 1\r\n");
    return 1;
  }
  lastSeq = api->levels->seq;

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
  say(", bass ");
  sayDec(maxBass);
  say(", treble ");
  sayDec(maxTreble);
  say(", beat ");
  sayDec(maxBeat);
  say("\r\n");
  check(seqMoves > 100, "the levels follow what is playing");
  check(maxLevel > 100 && maxChan0 > 150, "and show the notes");
  check(maxBeat > 100, "and the bass drum as a beat");

  api->adlibClose();
  say("SBTEST: core 1 load ");
  sayDec(SB_HEADER[SOUND_HDR_LOAD]);
  say(" per mille, peak ");
  sayDec(SB_HEADER[SOUND_HDR_PEAK]);
  say("; late writes ");
  sayDec(SB_HEADER[SOUND_HDR_LATE]);
  say("\r\n");
  check(SB_HEADER[SOUND_HDR_LATE] < 4, "no write was played after its time");

  say("SBTEST-DONE ");
  sayDec(failures);
  say("\r\n");
  return failures;
}
