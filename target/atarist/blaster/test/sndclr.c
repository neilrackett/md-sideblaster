/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: sndclr.c
 * Description: Test helper: clear the _SND cookie's DMA bit.
 *
 * Run from AUTO before BLASTER on an STE, it makes the machine look like
 * one whose TOS does not report DMA sound, so that only BLASTER's probe
 * of $FF8901 stands between it and real hardware. Hatari will not run
 * the TOS versions without a cookie jar on an STE, which is the case
 * the probe is for.
 */

#include <mint/osbind.h>
#include <stdint.h>

#define P_COOKIES (*(uint32_t *volatile *)0x5A0)

static long clearDmaBit(void) {
  uint32_t *c = P_COOKIES;

  for (; c && c[0]; c += 2)
    if (c[0] == 0x5F534E44UL) c[1] &= ~2UL; /* _SND */
  return 0;
}

int main(void) {
  (void)Supexec(clearDmaBit);
  (void)Cconws("SNDCLR: _SND DMA bit cleared\r\n");
  return 0;
}
