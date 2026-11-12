/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: sbtest.c
 * Description: Open MD/SideBlaster's OPL2 for ten seconds and report what
 * it costs the RP.
 *
 * For an STE or Mega STE with the Multi-device running MD/SideBlaster:
 * run it from AUTO or the desktop. While it is open the RP plays its test
 * pattern, an A major arpeggio, through the DMA, and this prints core 1's
 * load from the window header every second, then "SBTEST-DONE <n>".
 */

#include <mint/osbind.h>
#include <stdint.h>

#include "../src/blaster.h"

/* rp/src/include/sound.h: the header, in 16-bit words, at $FA2400 */
#define SB_HEADER ((volatile uint16_t *)0xFA2400UL)
#define SB_HDR_MAGIC 0
#define SB_HDR_LOAD 3
#define SB_HDR_PEAK 4
#define SB_MAGIC 0x5342

#define P_COOKIES (*(uint32_t *volatile *)0x5A0)

static uint32_t sbla;

static void say(const char *s) { (void)Cconws(s); }

static void sayDec(long v) {
  char b[12];
  int i = 11;

  b[i] = 0;
  do {
    b[--i] = (char)('0' + v % 10);
    v /= 10;
  } while (v);
  say(b + i);
}

static long findCookie(void) {
  uint32_t *c = P_COOKIES;

  for (; c && c[0]; c += 2)
    if (c[0] == BLASTER_ID) sbla = c[1];
  return 0;
}

int main(void) {
  struct blaster_api *api;
  int s;

  (void)Supexec(findCookie);
  api = (struct blaster_api *)sbla;
  if (!api || api->version < 2 || !(api->flags & BLASTER_FLAG_OPL2) ||
      !api->adlibOpen) {
    say("SBTEST: no MD/SideBlaster OPL2 (SBLA version 2)\r\n");
    say("SBTEST-DONE 1\r\n");
    return 1;
  }
  if (SB_HEADER[SB_HDR_MAGIC] != SB_MAGIC) {
    say("SBTEST: the RP's sound header is not there\r\n");
    say("SBTEST-DONE 1\r\n");
    return 1;
  }

  if (api->adlibOpen() != 0) {
    say("SBTEST: open failed\r\n");
    say("SBTEST-DONE 1\r\n");
    return 1;
  }
  say("SBTEST: open, playing the test pattern\r\n");

  for (s = 1; s <= 10; s++) {
    int v;
    for (v = 0; v < 50; v++) Vsync();
    say("SBTEST: ");
    sayDec(s);
    say(" s, core 1 load ");
    sayDec(SB_HEADER[SB_HDR_LOAD]);
    say(" per mille, peak ");
    sayDec(SB_HEADER[SB_HDR_PEAK]);
    say("\r\n");
  }

  api->adlibClose();
  say("SBTEST-DONE 0\r\n");
  return 0;
}
