/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: sbexit.c
 * Description: Open MD/SideBlaster's OPL, start a note and end without
 * closing it, as a crashing or careless program would. Run from AUTO
 * before SBTEST.PRG, which checks that the resident noticed and stopped
 * the DMA.
 */

#include <mint/osbind.h>
#include <stdint.h>

#include "../src/blaster.h"

#define P_COOKIES (*(uint32_t *volatile *)0x5A0)

static uint32_t sbla;

static long findCookie(void) {
  uint32_t *c = P_COOKIES;

  for (; c && c[0]; c += 2)
    if (c[0] == BLASTER_ID) sbla = c[1];
  return 0;
}

int main(void) {
  const struct blaster_api *api;
  int i;

  (void)Supexec(findCookie);
  api = (const struct blaster_api *)sbla;
  if (!api || api->version < 3 || api->adlibOpen() != 0) {
    (void)Cconws("SBEXIT: no MD/SideBlaster OPL3\r\n");
    return 1;
  }
  api->adlibWrite(0x20, 0x21);
  api->adlibWrite(0x23, 0x21);
  api->adlibWrite(0x40, 0x3F);
  api->adlibWrite(0x43, 0x06);
  api->adlibWrite(0x60, 0xF0);
  api->adlibWrite(0x63, 0xF0);
  api->adlibWrite(0xA0, 0x44);
  api->adlibWrite(0xB0, 0x32); /* key on, about 330 Hz, and held */
  for (i = 0; i < 25; i++) {
    Vsync();
    api->adlibDelay(20000);
  }
  (void)Cconws("SBEXIT: leaving it open\r\n");
  return 0;
}
