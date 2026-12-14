/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: main.c
 * Description: MD/SideBlaster DMA sound emulator: install and stay
 * resident.
 *
 * Run from AUTO on a plain 68000 ST. It sets the _SND cookie's DMA bit,
 * publishes its API as the 'SBLA' cookie and hooks the bus error vector,
 * so that software which checks _SND finds STE DMA sound at $FF8900 and
 * hears it through the YM. _MCH is left alone: the machine is still an
 * ST, and software that keys off _MCH is not this program's business.
 *
 * It refuses, and stays out of the way, when the machine already has
 * DMA sound (the registers answer, or _SND says so), when the CPU is
 * not a 68000 (the decoder knows only the 68000's bus error frame), or
 * when it is already installed.
 */

#include <mint/basepage.h>
#include <mint/osbind.h>

#include "backend.h"
#include "blaster.h"
#include "jar.h"

#define COOKIE_CPU 0x5F435055UL /* '_CPU' */
#define COOKIE_SND 0x5F534E44UL /* '_SND' */
#define XBRA_MAGIC 0x58425241UL /* 'XBRA' */
#define SND_YM 1
#define SND_DMA8 2

#define VEC_BUSERR (*(volatile uint32_t *)0x8)
#define SYSBASE (*(uint32_t *volatile *)0x4F2)

enum { OK, REFUSE_CPU, REFUSE_SND, REFUSE_HW, REFUSE_TWICE, FAIL_JAR };

static const char *const reasons[] = {
    "",
    "Not a 68000: not installed.\r\n",
    "_SND already reports DMA sound: not installed.\r\n",
    "This machine has DMA sound: not installed.\r\n",
    "Already installed.\r\n",
    "No room in the cookie jar: not installed.\r\n",
};

/* buserr.S */
extern void buserr_entry(void);
extern uint32_t buserr_old;
extern long buserr_probe(volatile void *addr);

/* No OPL here: writes go nowhere and status reads as 0, so AdLib
 * detection fails as it should. */
static void apiAdlibWrite(long reg, long val) {
  (void)reg;
  (void)val;
}

static long apiAdlibStatus(void) { return 0; }

static struct blaster_api api = {
    BLASTER_ID,       BLASTER_API_VERSION, BLASTER_BACKEND_SW,
    BLASTER_FLAG_DMA, apiAdlibWrite,       apiAdlibStatus,
    &blaster_stats,   &blaster_log,  0, 0, 0, 0, 0, 0, 0, 0, /* no OPL: version 1 */
};

/* Timer D data for each Rsconf baud rate code, at TOS's /4 prescale. */
static const uint8_t baudTddr[] = {1,  2,  4,  5,   8,   10,  11,
                                   16, 32, 64, 96, 128, 143, 175};

static uint8_t serialTddr = 2; /* 9600 baud, TOS's default */
static uint8_t sndAdded;

static long readOsVersion(void) {
  const uint16_t *os = (const uint16_t *)SYSBASE[2]; /* os_beg */
  return os[1];
}

/* Is a handler with this XBRA id anywhere in the vector's chain? */
static int xbraHas(uint32_t vec, uint32_t id) {
  const uint32_t *p = *(const uint32_t *volatile *)vec;
  int n;

  for (n = 0; p && n < 32; n++) {
    if (p[-3] != XBRA_MAGIC) return 0;
    if (p[-2] == id) return 1;
    p = (const uint32_t *)p[-1];
  }
  return 0;
}

static long install(void) {
  uint16_t sr = blaster_ipl7();
  uint32_t *cpu = jar_find(COOKIE_CPU);
  uint32_t *snd = jar_find(COOKIE_SND);
  uint32_t *sbla = jar_find(BLASTER_ID);
  long rc = OK;

  /* Ourselves before _SND, which a copy of us already running has set.
   * An SBLA cookie that is the Multi-device's (an OPL2 on an STE) is not
   * us: let _SND say why we are not needed. */
  if (cpu && *cpu)
    rc = REFUSE_CPU;
  else if ((sbla && ((const struct blaster_api *)*sbla)->backend ==
                        BLASTER_BACKEND_SW) ||
           xbraHas(0x8, BLASTER_ID))
    rc = REFUSE_TWICE;
  else if (snd && (*snd & SND_DMA8))
    rc = REFUSE_SND;
  else if (buserr_probe((volatile void *)0xFFFF8901))
    rc = REFUSE_HW;
  else if (!jar_add(BLASTER_ID, (uint32_t)&api))
    rc = FAIL_JAR;

  if (rc == OK) {
    /* look again: adding a cookie may have moved the jar */
    snd = jar_find(COOKIE_SND);
    if (snd) {
      *snd |= SND_DMA8;
      sndAdded = 1;
    } else {
      sndAdded = (uint8_t)jar_add(COOKIE_SND, SND_YM | SND_DMA8);
    }
    backend_init(serialTddr);
    buserr_old = VEC_BUSERR;
    VEC_BUSERR = (uint32_t)buserr_entry;
  }

  blaster_iplRestore(sr);
  return rc;
}

static void say(const char *s) { (void)Cconws(s); }

static void putHex(uint32_t v) {
  char buf[8];
  int i;

  for (i = 5; i >= 0; i--) {
    buf[i] = "0123456789ABCDEF"[v & 15];
    v >>= 4;
  }
  buf[6] = 0;
  say(buf);
}

int main(void) {
  long rc;

  say("MD/SideBlaster DMA sound emulator " VERSION "\r\n");

  /* Rsconf reports the baud rate only from TOS 1.04 */
  if (Supexec(readOsVersion) >= 0x0104) {
    long code = Rsconf(-2, -1, -1, -1, -1, -1);
    if (code >= 0 && code < (long)sizeof(baudTddr))
      serialTddr = baudTddr[code];
  }

  rc = Supexec(install);
  if (rc != OK) {
    say(reasons[rc]);
    return 1;
  }

  if (!sndAdded) say("Could not set _SND: software will not see it.\r\n");
  say("STE DMA sound on $FF8900, through the YM. API at $");
  putHex((uint32_t)&api);
  say(".\r\n");

  /* Keep the whole image: the handlers, the tables and the jar. */
  Ptermres(_base->p_tlen + _base->p_dlen + _base->p_blen + 256, 0);
  return 0; /* not reached */
}
