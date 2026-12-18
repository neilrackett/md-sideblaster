| Copyright (C) 2026 Neil Rackett
| SPDX-License-Identifier: GPL-3.0-or-later

| Timer D replay: one output sample per interrupt, 6269 Hz.
|
| Two entry points, mono and stereo, each with its own XBRA header so
| either can sit in $110. backend_sw.c installs the one the mode
| register asks for and patches its step: the bytes to advance per tick,
| which decimates the faster rates to the output rate. The buffer is
| read live at the play position, never cached, because programs often
| mix only just ahead of it.
|
| At the frame end dmaregs_frameEnd (C) loops or stops and counts the
| event for Timer A. A Timer A event that is due is delivered here, by
| calling the program's handler through $134 with the frame an MFP
| interrupt would have pushed. Timer A shares IPL 6 with Timer D, so if
| this interrupt could run, so could Timer A: what is left to honour is
| IERA, IMRA and not calling it again from inside itself.
|
| Each ISR saves only what it uses, a0 and d0 (d1 too, briefly, in
| stereo), because every cycle here is spent 6269 times a second.

#include "blaster_emu.h"

#ifdef BACKEND_SW
#include "backend_sw.inc"
#endif

        .text
        .even

| After the sample is fetched: d0 = sample, a0 = its address.
        .macro  ADVANCE_AND_OUT step_label
\step_label:
        lea     1(%a0),%a0              | displacement patched to the step
        move.l  %a0,_replay+REPLAY_POS
        cmp.l   _replay+REPLAY_CUREND,%a0
        bcc     isr_frameEnd_\step_label
        BACKEND_OUT
        bra     isr_tail
isr_frameEnd_\step_label:
        BACKEND_OUT
        bra     isr_frameEnd
        .endm

        .ascii  "XBRA"
        .ascii  "SBLA"
        .globl  _replay_oldMono
_replay_oldMono:
        .long   0
        .globl  _replay_isrMono
_replay_isrMono:
        move.l  %d0,-(%sp)
        move.l  %a0,-(%sp)
        move.l  _replay+REPLAY_POS,%a0
        moveq   #0,%d0
        move.b  (%a0),%d0
        .globl  _replay_stepMono
        ADVANCE_AND_OUT _replay_stepMono

        .ascii  "XBRA"
        .ascii  "SBLA"
        .globl  _replay_oldStereo
_replay_oldStereo:
        .long   0
        .globl  _replay_isrStereo
_replay_isrStereo:
        move.l  %d0,-(%sp)
        move.l  %a0,-(%sp)
        move.l  %d1,-(%sp)
        move.l  _replay+REPLAY_POS,%a0
        move.b  (%a0),%d0               | left
        ext.w   %d0
        move.b  1(%a0),%d1              | right
        ext.w   %d1
        add.w   %d1,%d0
        asr.w   #1,%d0
        and.w   #0xFF,%d0
        move.l  (%sp)+,%d1
        .globl  _replay_stepStereo
        ADVANCE_AND_OUT _replay_stepStereo

| The ramp, which comes before either. The YM is quiet at the bottom of
| its range and the replay's silence is the middle, so going straight
| from one to the other clicks. This plays samples from -128 up to 0,
| two levels a tick, then hands over to the replay ISR in _replay_rampTo:
| 65 ticks, 10 ms. The position stands still meanwhile, so the program's
| sound starts 10 ms late.
        .ascii  "XBRA"
        .ascii  "SBLA"
        .globl  _replay_oldRamp
_replay_oldRamp:
        .long   0
        .globl  _replay_isrRamp
_replay_isrRamp:
        move.l  %d0,-(%sp)
        move.l  %a0,-(%sp)
        moveq   #0,%d0
        move.b  _replay_rampSample,%d0
        bne.s   1f
        move.l  _replay_rampTo,0x110.w  | 0, the replay's silence: hand over
1:      addq.b  #2,_replay_rampSample
        BACKEND_OUT
        bra     isr_tail

| The frame has ended: loop or stop, in C. d0 and a0 are saved already;
| d1 and a1 are the rest of what C may clobber.
isr_frameEnd:
        movem.l %d1/%a1,-(%sp)
        jsr     _dmaregs_frameEnd
        movem.l (%sp)+,%d1/%a1

isr_tail:
        move.b  #0xEF,0xFFFFFA11.w      | Timer D end of interrupt
        tst.b   _replay+REPLAY_TAPENDING
        bne.s   try_ta
restore:
        move.l  (%sp)+,%a0
        move.l  (%sp)+,%d0
        rte

| A Timer A event is due. IERA clear drops it, as the MFP would; IMRA
| clear, or being inside the handler already, leaves it pending.
try_ta:
        tst.b   _replay+REPLAY_TABUSY
        bne.s   restore
        btst    #5,0xFFFFFA07.w         | IERA
        beq.s   ta_drop
        btst    #5,0xFFFFFA13.w         | IMRA
        beq.s   restore
        clr.b   _replay+REPLAY_TAPENDING
        st      _replay+REPLAY_TABUSY
        addq.l  #1,_blaster_stats+STATS_TAFIRED
        pea     ta_back(%pc)
        move.w  %sr,-(%sp)              | IPL 6, as an MFP interrupt sets it
        move.l  0x134.w,-(%sp)
        rts
ta_back:
        sf      _replay+REPLAY_TABUSY
        bra.s   restore
ta_drop:
        clr.b   _replay+REPLAY_TAPENDING
        bra.s   restore
