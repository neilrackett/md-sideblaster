/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: jar.c
 * Description: Cookie jar lookup and insertion, creating or enlarging
 * the jar when it has to.
 *
 * TOS 1.00 to 1.04 have no jar at all (it came with 1.06), and any jar
 * can be full. Either way the entries go into a jar in this program's
 * resident memory, with a reset handler (reset.S) that empties
 * _p_cookies on a warm reset, which TOS before 1.06 would not.
 *
 * The terminating entry's value is the jar's total size in entries, as
 * Atari defines it. Everything here runs in supervisor mode.
 */

#include "jar.h"

#define P_COOKIES (*(struct cookie *volatile *)0x5A0)
#define RESVALID (*(volatile uint32_t *)0x426)
#define RESVECTOR (*(volatile uint32_t *)0x42A)
#define RESMAGIC 0x31415926UL

#define OWN_SIZE 64

struct cookie {
  uint32_t id;
  uint32_t value;
};

extern void reset_handler(void);
extern uint32_t reset_oldVector;
extern uint32_t reset_oldValid;

static struct cookie own[OWN_SIZE];

uint32_t *jar_find(uint32_t id) {
  struct cookie *c = P_COOKIES;

  if (!c) return 0;
  for (; c->id; c++)
    if (c->id == id) return &c->value;
  return 0;
}

static void hookReset(void) {
  reset_oldValid = RESVALID;
  reset_oldVector = RESVECTOR;
  RESVECTOR = (uint32_t)reset_handler;
  RESVALID = RESMAGIC;
}

int jar_add(uint32_t id, uint32_t value) {
  struct cookie *jar = P_COOKIES;
  unsigned used = 0, size = 0, i;

  if (jar) {
    while (jar[used].id) used++;
    size = jar[used].value;
  }

  if (!jar || used + 2 > size) {
    if (jar == own || used + 2 > OWN_SIZE) return 0;
    for (i = 0; i < used; i++) own[i] = jar[i];
    own[used].id = 0;
    own[used].value = OWN_SIZE;
    P_COOKIES = own;
    hookReset();
    jar = own;
    size = OWN_SIZE;
  }

  /* the new terminator first, so a reader never runs off the end */
  jar[used + 1].id = 0;
  jar[used + 1].value = size;
  jar[used].value = value;
  jar[used].id = id;
  return 1;
}
