/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: ymconv_test.c
 * Description: Host test for the OPL-to-YM conversion (ymconv.h), driven
 * through the same dbopl the RP runs: notes come out at their pitch and
 * loudness, the loudest three win, the drums become noise, a released
 * note falls silent, and a voice keeps its YM channel. Run it with
 * `make -C rp/test`.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "include/sound.h"
#include "include/ymconv.h"

static int failures;
static void check(int ok, const char *what)
{
    printf("%-60s %s\n", what, ok ? "ok" : "FAIL");
    if (!ok) failures++;
}

static Chip chip;
static int32_t buf[2048];

static void w(int reg, int val) { Chip__WriteReg(&chip, (Bit32u)reg, (Bit8u)val); }

static void run(int ms)
{
    Bitu n = (Bitu)(SOUND_RATE * ms / 1000);
    while (n > 0) {
        Bitu k = n < 1024 ? n : 1024;
        Chip__GenerateBlock2(&chip, k, buf);
        n -= k;
    }
}

/* a plain sine on channel ch, at level tl (0 loudest) */
static void sine(int ch, int tl)
{
    static const int op[9] = {0, 1, 2, 8, 9, 10, 16, 17, 18};
    int m = op[ch], c = op[ch] + 3;
    w(0x20 + m, 0x21);
    w(0x20 + c, 0x21);
    w(0x40 + m, 0x3F);
    w(0x40 + c, tl);
    w(0x60 + m, 0xF0);
    w(0x60 + c, 0xF0);
    w(0x80 + m, 0x0F);
    w(0x80 + c, 0x0F);
    w(0xC0 + ch, 0);
}

static void key(int ch, int block, int fnum, int on)
{
    w(0xA0 + ch, fnum & 0xFF);
    w(0xB0 + ch, (on ? 0x20 : 0) | block << 2 | fnum >> 8);
}

static int voices(const uint8_t *r)
{
    return (r[8] != 0) + (r[9] != 0) + (r[10] != 0);
}

int main(void)
{
    ymconv_state s;
    uint8_t r[YMCONV_REGS];
    int p, k;

    printf("ymconv: an OPL as notes on the YM\n\n");
    DBOPL_InitTables();
    Chip__Chip(&chip);
    Chip__Setup(&chip, SOUND_RATE);
    ymconv_reset(&s);

    sine(0, 0);
    key(0, 4, 580, 1); /* A4 */
    run(50);
    ymconv_frame(&s, &chip, r);
    p = r[0] | r[1] << 8;
    printf("    A4: period %d (440 Hz is %d), volume %d, mixer %02X\n", p,
           125000 / 440, r[8], r[7]);
    check(abs(p - 125000 / 440) <= 2, "a note comes out at its pitch");
    check(r[8] >= 13 && voices(r) == 1, "loud, and alone");
    check((r[7] & 0x3F) == 0x3E, "tone A on, everything else off");

    sine(1, 8);
    key(1, 4, 869, 1); /* E5, 6 dB down */
    sine(2, 16);
    key(2, 5, 580, 1); /* A5, 12 dB down */
    sine(3, 40);
    key(3, 3, 580, 1); /* A3, 30 dB down: the fourth, so left out */
    run(50);
    ymconv_frame(&s, &chip, r);
    check(voices(r) == 3, "four notes: the YM plays three");
    check((r[0] | r[1] << 8) == p && s.voice[0] == 0,
          "the first note keeps channel A");
    {
        int loud = 0;
        for (k = 0; k < 3; k++)
            if (s.voice[k] == 3) loud = 1;
        check(!loud, "the quietest is the one left out");
        check(r[8] > r[9] && r[9] > r[10], "and the levels follow the notes'");
    }

    key(1, 4, 869, 0); /* E5 off: it fades fast */
    run(100);
    ymconv_frame(&s, &chip, r);
    printf("    after E5's release: voices %d %d %d, volumes %d %d %d\n",
           s.voice[0], s.voice[1], s.voice[2], r[8], r[9], r[10]);
    {
        int e5 = 0, a3 = 0;
        for (k = 0; k < 3; k++) {
            if (s.voice[k] == 1) e5 = 1;
            if (s.voice[k] == 3) a3 = 1;
        }
        check(!e5 && a3, "a released note goes, and the next takes its place");
        check(s.voice[0] == 0, "while channel A's note stays where it was");
    }

    /* rhythm mode: a hi-hat is noise */
    key(0, 4, 580, 0);
    key(2, 5, 580, 0);
    key(3, 3, 580, 0);
    run(200);
    w(0x31, 0x01); /* the hi-hat: channel 7's first operator, decaying */
    w(0x51, 0x00);
    w(0x71, 0xF6);
    w(0x91, 0xF6);
    w(0xA7, 0x00);
    w(0xB7, 0x0A);
    w(0xBD, 0x21);
    run(5);
    ymconv_frame(&s, &chip, r);
    printf("    hi-hat: mixer %02X, noise period %d, volumes %d %d %d\n", r[7],
           r[6], r[8], r[9], r[10]);
    {
        int noise = -1;
        for (k = 0; k < 3; k++)
            if (s.voice[k] == YMCONV_NOISE) noise = k;
        check(noise >= 0 && !(r[7] & (8 << noise)) && (r[7] & (1 << noise)),
              "the hi-hat is noise, with its channel's tone off");
        check(r[6] == 1, "bright noise for the metal");
    }

    printf("\n%s\n", failures ? "FAILED" : "all checks passed");
    return failures ? 1 : 0;
}
