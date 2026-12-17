/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: sbstream_test.c
 * Description: Host test for MD/SideBlaster's stream timing and levels
 * (sbstream.h).
 *
 * The music's timing is what is at stake. A program ticking at 560 Hz
 * and a hook ticking at 50 Hz must come out as notes 560 Hz apart, a
 * fixed latency after they were made, and never in a different order;
 * a program that keeps no time must still be heard promptly. The levels
 * must put a low note in the bass and a high one in the treble. Run it
 * with `make -C rp/test`.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "include/sbstream.h"
#include "include/sound.h"

static int failures;
static void check(int ok, const char *what)
{
    printf("%-60s %s\n", what, ok ? "ok" : "FAIL");
    if (!ok) failures++;
}

static uint16_t overflowed[4096];
static unsigned nOverflowed;
static void overflow(void *ctx, uint16_t w)
{
    (void)ctx;
    if (nOverflowed < 4096) overflowed[nOverflowed++] = w;
}

static sbstream s;

/* Pop everything, recording where each write was due. */
static unsigned drain(uint16_t *pos, uint16_t *word, unsigned max)
{
    unsigned n = 0;
    while (s.head != s.tail && n < max) {
        pos[n] = s.q[s.head].pos;
        word[n] = s.q[s.head].word;
        s.head = (uint16_t)((s.head + 1u) % SBSTREAM_QUEUE);
        n++;
    }
    return n;
}

int main(void)
{
    static uint16_t ev[2048], pos[8192], word[8192];
    unsigned n, total = 0;
    uint16_t heard = 1000, now = 0, first;
    double tickFrames = SOUND_RATE / 560.0, acc = 0;
    int worst = 0, order = 1;

    printf("sbstream: timing\n\n");

    /* A program at 560 Hz writing one key-on a tick, the hook at 50 Hz
     * sending what it made; the ST's DMA hears 25033/50 frames a tick. */
    sbstream_reset(&s, SOUND_LATENCY);
    for (int hook = 0; hook < 200; hook++) {
        unsigned k = 0;
        first = now;
        for (int tick = 0; tick < 11 + (hook % 5 == 0); tick++) {
            uint16_t d;
            ev[k++] = (uint16_t)(0xB000 | (total + tick) % 256);
            acc += tickFrames;
            d = (uint16_t)acc;
            acc -= d;
            ev[k++] = SBSTREAM_DELAY;
            ev[k++] = d;
            now = (uint16_t)(now + d);
        }
        sbstream_frame(&s, heard, now, first, ev, k, overflow, NULL);
        heard = (uint16_t)(heard + 25033 / 50 + (hook % 3 == 0));
        n = drain(pos + total, word + total, 8192 - total);
        total += n;
    }
    check(total > 2000 && nOverflowed == 0, "every write is queued");
    for (unsigned i = 1; i < total; i++) {
        int gap = (int16_t)(uint16_t)(pos[i] - pos[i - 1]);
        if (gap < 0) order = 0;
        /* after the clock has settled, ticks keep their spacing */
        if (i > 400) {
            int err = abs(gap - (int)(tickFrames + 0.5));
            if (err > worst) worst = err;
        }
    }
    check(order, "never out of order");
    printf("    worst spacing error after settling: %d frames\n", worst);
    check(worst <= 2, "560 Hz ticks stay 560 Hz apart, within 2 frames");
    {
        /* the last write was made "now": it must land a latency after
         * what the ST was hearing when it was sent */
        uint16_t lastHeard = (uint16_t)(heard - 25033 / 50 - 1);
        int lat = (int16_t)(uint16_t)(pos[total - 1] - lastHeard);
        printf("    last write's latency: %d frames (target %u)\n", lat,
               SOUND_LATENCY);
        check(abs(lat - (int)SOUND_LATENCY) < 120,
              "writes land about SOUND_LATENCY after they were made");
    }

    /* A program that never calls adlibDelay. */
    sbstream_reset(&s, SOUND_LATENCY);
    heard = 5000;
    for (int hook = 0; hook < 6; hook++) {
        ev[0] = 0x4010;
        sbstream_frame(&s, heard, 77, 77, ev, 1, overflow, NULL);
        n = drain(pos, word, 10);
        if (hook >= SBSTREAM_STILL_FRAMES) {
            check(n == 1 && pos[0] == (uint16_t)(heard + SOUND_LATENCY),
                  "no delays: a write plays a latency after its tick");
        }
        heard = (uint16_t)(heard + 500);
    }

    /* A program that opens, then does something slow (prints, loads)
     * before its music starts: two of our ticks in which its time stands
     * still, then its first note, made at the time it opened, and its
     * ticks from there. The first note must keep its distance from the
     * second, as SBYM's did not until the clock followed now meanwhile. */
    sbstream_reset(&s, SOUND_LATENCY);
    heard = 7000;
    sbstream_frame(&s, heard, 300, 300, ev, 0, overflow, NULL);
    heard = (uint16_t)(heard + 500);
    sbstream_frame(&s, heard, 300, 300, ev, 0, overflow, NULL);
    for (int k = 0; k < 4; k++) {
        heard = (uint16_t)(heard + 500);
        ev[0] = (uint16_t)(0x4020 + k);
        ev[1] = SBSTREAM_DELAY;
        ev[2] = 500;
        sbstream_frame(&s, heard, (uint16_t)(800 + 500 * k),
                       (uint16_t)(300 + 500 * k), ev, 3, overflow, NULL);
    }
    n = drain(pos, word, 10);
    {
        int even = n == 4;
        for (unsigned i = 1; i < n; i++)
            if ((uint16_t)(pos[i] - pos[i - 1]) != 500) even = 0;
        check(even, "a slow start: the first note keeps its distance");
    }

    /* A big step back in the clock must not reorder writes. */
    sbstream_reset(&s, SOUND_LATENCY);
    ev[0] = 0xA011;
    sbstream_frame(&s, 1000, 100, 100, ev, 1, overflow, NULL);
    ev[0] = 0xA012;
    sbstream_frame(&s, 1000, 120, 119, ev, 1, overflow, NULL);
    n = drain(pos, word, 10);
    check(n == 2 && (int16_t)(uint16_t)(pos[1] - pos[0]) >= 0,
          "a clock that steps back cannot reorder writes");

    /* Bank and reset markers travel in order with the writes; anything
     * else in $00xx is dropped, and so is a delay's count. */
    sbstream_reset(&s, SOUND_LATENCY);
    {
        uint16_t e[] = {SBSTREAM_RESET, SBSTREAM_BANK1, 0x0501, 0x0007,
                        SBSTREAM_DELAY, 0x0010, SBSTREAM_BANK0, 0xB020};
        sbstream_frame(&s, 0, 0x20, 0x10, e, 8, overflow, NULL);
        n = drain(pos, word, 10);
        check(n == 5 && word[0] == SBSTREAM_RESET &&
                  word[1] == SBSTREAM_BANK1 && word[2] == 0x0501 &&
                  word[3] == SBSTREAM_BANK0 && word[4] == 0xB020,
              "markers keep their place; unknown controls are dropped");
        check((uint16_t)(pos[3] - pos[2]) == 0x10,
              "a delay moves what follows it on");
    }

    /* due and until. */
    sbstream_reset(&s, SOUND_LATENCY);
    ev[0] = 0x2001;
    sbstream_frame(&s, 0, 0, 0, ev, 1, overflow, NULL);
    {
        uint16_t at = s.q[s.head].pos, w;
        check(sbstream_until(&s, (uint16_t)(at - 40), 64) == 40,
              "until counts the frames to the next write");
        check(sbstream_until(&s, (uint16_t)(at - 100), 64) == 64,
              "until stops at its limit");
        check(!sbstream_due(&s, (uint16_t)(at - 1), &w),
              "a write is not due before its frame");
        check(sbstream_due(&s, at, &w) && w == 0x2001 && s.late == 0,
              "it is due at its frame, and not late");
    }
    ev[0] = 0x2002;
    sbstream_frame(&s, 0, 0, 0, ev, 1, overflow, NULL);
    {
        uint16_t at = s.q[s.head].pos, w;
        check(sbstream_due(&s, (uint16_t)(at + 5), &w) && s.late == 1,
              "one played after its frame is counted late");
    }

    /* A full queue plays everything at once, in order. */
    sbstream_reset(&s, SOUND_LATENCY);
    nOverflowed = 0;
    for (unsigned i = 0; i < SBSTREAM_QUEUE + 10; i++)
        ev[0] = (uint16_t)(0x2000 + i % 256),
        sbstream_frame(&s, 0, 0, 0, ev, 1, overflow, NULL);
    check(nOverflowed == SBSTREAM_QUEUE && overflowed[0] == 0x2000 &&
              overflowed[SBSTREAM_QUEUE - 1] ==
                  (uint16_t)(0x2000 + (SBSTREAM_QUEUE - 1) % 256),
          "a full queue is played at once, oldest first");

    /* A move to another output plays what was waiting, now, in order,
     * and leaves the queue empty. */
    sbstream_reset(&s, SOUND_LATENCY);
    nOverflowed = 0;
    ev[0] = 0x2001;
    ev[1] = SBSTREAM_DELAY;
    ev[2] = 100;
    ev[3] = 0x2002;
    sbstream_frame(&s, 0, 100, 0, ev, 4, overflow, NULL);
    sbstream_flush(&s, overflow, NULL);
    check(nOverflowed == 2 && overflowed[0] == 0x2001 &&
              overflowed[1] == 0x2002 && s.head == s.tail,
          "a flush plays what waits, in order, and empties the queue");

    /* The resident holds a program's delays back until its next write
     * (sb_flush), while its time moves on every tick: a write every
     * fourth 560 Hz tick keeps its spacing. */
    {
        uint16_t pend = 0, t = 0, tc = 0;
        unsigned ticks = 0, m = 0;

        sbstream_reset(&s, SOUND_LATENCY);
        heard = 1000;
        acc = 0;
        for (int hook = 0; hook < 100; hook++) {
            unsigned k = 0;
            uint16_t at = tc;
            for (int tick = 0; tick < 11 + (hook % 5 == 0); tick++) {
                uint16_t d;
                if (++ticks % 4 == 0) {
                    if (pend) {
                        ev[k++] = SBSTREAM_DELAY;
                        ev[k++] = pend;
                        tc = (uint16_t)(tc + pend);
                        pend = 0;
                    }
                    ev[k++] = 0xB020;
                }
                acc += tickFrames;
                d = (uint16_t)acc;
                acc -= d;
                pend = (uint16_t)(pend + d);
                t = (uint16_t)(t + d);
            }
            sbstream_frame(&s, heard, t, at, ev, k, overflow, NULL);
            heard = (uint16_t)(heard + 25033 / 50 + (hook % 3 == 0));
            m += drain(pos + m, word + m, 8192 - m);
        }
        worst = 0;
        for (unsigned i = 100; i < m; i++) {
            int err = abs((int16_t)(uint16_t)(pos[i] - pos[i - 1]) -
                          (int)(4 * tickFrames + 0.5));
            if (err > worst) worst = err;
        }
        check(m > 200 && worst <= 2,
              "delays held back to the next write keep its spacing");
    }

    /* A lull: a write, then nothing but time for a while, as when a game
     * goes quiet between two sounds. The resident sends the time in
     * pieces of at most SB_PEND_MAX ($4000) frames, so the RP places
     * nothing meanwhile. Positions wrap every 65,536 frames (2.6 s), and
     * the first write after a lull of 1.3 s or more used to be compared
     * with the last one placed before it, read as earlier, held at that
     * stale frame until the count came round again, and bunched with the
     * writes after it. Every lull must leave the writes where their time
     * says, a tick apart. */
    {
        const double secs[] = {0.5, 1.5, 2.0, 2.5, 4.0};
        const uint16_t tick = 45; /* a 560 Hz tick, in frames */

        for (unsigned j = 0; j < sizeof secs / sizeof secs[0]; j++) {
            unsigned hooks = (unsigned)(secs[j] * 50), k;
            uint16_t t = 0, tc = 0, pend = 0, at, p1, p2, p3;
            char what[80];

            sbstream_reset(&s, SOUND_LATENCY);
            heard = 3000;
            ev[0] = 0xB030;
            sbstream_frame(&s, heard, t, t, ev, 1, overflow, NULL);
            drain(pos, word, 10);
            p1 = pos[0];
            for (unsigned h = 0; h < hooks; h++) {
                heard = (uint16_t)(heard + 500);
                t = (uint16_t)(t + 500);
                pend = (uint16_t)(pend + 500);
                at = tc;
                k = 0;
                if (pend >= 0x4000) {
                    ev[k++] = SBSTREAM_DELAY;
                    ev[k++] = pend;
                    tc = (uint16_t)(tc + pend);
                    pend = 0;
                }
                sbstream_frame(&s, heard, t, at, ev, k, overflow, NULL);
            }
            /* the next hook tick: what was held, and two writes a
             * tick apart */
            heard = (uint16_t)(heard + 500);
            t = (uint16_t)(t + 500);
            pend = (uint16_t)(pend + 500 - tick);
            at = tc;
            k = 0;
            ev[k++] = SBSTREAM_DELAY;
            ev[k++] = pend;
            ev[k++] = 0xB031;
            ev[k++] = SBSTREAM_DELAY;
            ev[k++] = tick;
            ev[k++] = 0xB032;
            sbstream_frame(&s, heard, t, at, ev, k, overflow, NULL);
            n = drain(pos, word, 10);
            p2 = n > 0 ? pos[0] : 0;
            p3 = n > 1 ? pos[1] : 0;
            at = (uint16_t)(p1 + (hooks + 1) * 500u - tick);
            printf("    after %.1f s: placed %d frames from its time, "
                   "%d apart\n", secs[j], (int16_t)(uint16_t)(p2 - at),
                   (int16_t)(uint16_t)(p3 - p2));
            snprintf(what, sizeof what,
                     "a %.1f s lull leaves the next writes on time", secs[j]);
            check(n == 2 && p2 == at && (uint16_t)(p3 - p2) == tick, what);
        }
    }

    printf("\nsbstream: levels\n\n");
    check(sblevels_log(0) == 0 && sblevels_log(1) == 0 &&
              sblevels_log(2) == 16 && sblevels_log(3) == 24 &&
              sblevels_log(1024) == 160 && sblevels_log(1u << 20) == 255,
          "levels are 16 to a doubling, clamped at 255");
    {
        sblevels l;
        sblevel_record r;
        int t = 0;

        sblevels_reset(&l);
        for (int b = 0; b < 4; b++) {
            for (unsigned i = 0; i < SOUND_BLOCK_FRAMES; i++, t++)
                sblevels_add(&l, (t / 208) % 2 ? 8000 : -8000); /* 60 Hz */
            memset(&r, 0, sizeof r);
            sblevels_finish(&l, &r);
        }
        printf("    60 Hz:  level %u bands %u %u %u %u\n", r.level,
               r.band[0], r.band[1], r.band[2], r.band[3]);
        check(r.band[0] > r.band[3] + 20, "a low note is in the bass");

        sblevels_reset(&l);
        for (int b = 0; b < 4; b++) {
            for (unsigned i = 0; i < SOUND_BLOCK_FRAMES; i++, t++)
                sblevels_add(&l, (t / 2) % 2 ? 8000 : -8000); /* 6 kHz */
            memset(&r, 0, sizeof r);
            sblevels_finish(&l, &r);
        }
        printf("    6 kHz:  level %u bands %u %u %u %u\n", r.level,
               r.band[0], r.band[1], r.band[2], r.band[3]);
        check(r.band[3] > r.band[0] + 20, "a high note is in the treble");

        /* silence, then a thump: a beat */
        sblevels_reset(&l);
        for (int b = 0; b < 8; b++) {
            for (unsigned i = 0; i < SOUND_BLOCK_FRAMES; i++, t++)
                sblevels_add(&l, b < 7 ? 0 : ((t / 208) % 2 ? 12000 : -12000));
            memset(&r, 0, sizeof r);
            sblevels_finish(&l, &r);
        }
        check(r.beat == 255, "bass out of silence is a full beat");
        for (int b = 0; b < 40; b++) {
            for (unsigned i = 0; i < SOUND_BLOCK_FRAMES; i++, t++)
                sblevels_add(&l, (t / 208) % 2 ? 12000 : -12000);
            memset(&r, 0, sizeof r);
            sblevels_finish(&l, &r);
        }
        check(r.beat == 0, "steady bass is no beat");
    }

    printf("\n%s\n", failures ? "FAILED" : "all checks passed");
    return failures ? 1 : 0;
}
