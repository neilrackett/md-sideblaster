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

#define ADLIB_IMPLEMENTATION
#include "../src/adlib.h"

int main(void) {
  int i;

  if (!adlib_init() || adlib_open() != 0) {
    (void)Cconws("SBEXIT: no MD/SideBlaster OPL3\r\n");
    return 1;
  }
  adlib_write(0x20, 0x21);
  adlib_write(0x23, 0x21);
  adlib_write(0x40, 0x3F);
  adlib_write(0x43, 0x06);
  adlib_write(0x60, 0xF0);
  adlib_write(0x63, 0xF0);
  adlib_write(0xA0, 0x44);
  adlib_write(0xB0, 0x32); /* key on, about 330 Hz, and held */
  for (i = 0; i < 25; i++) {
    Vsync();
    adlib_delay_us(20000);
  }
  (void)Cconws("SBEXIT: leaving it open\r\n");
  return 0;
}
