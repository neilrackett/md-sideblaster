| Copyright (C) 2026 Neil Rackett
| SPDX-License-Identifier: GPL-3.0-or-later

| DMATEST's asm half: the instruction forms real STE code uses on the
| DMA sound registers, which C cannot be relied on to produce, and the
| handlers and timing loops that have to be exact.
|
| Everything here runs in supervisor mode with playback stopped, and
| uses the frame start registers as scratch: they read back what was
| written (high byte masked to 4 MB, low byte even) and do nothing until
| playback starts.

        .text
        .even

| long dmatest_forms(void)
|
| 0 if every form did what an STE does with it, else the number of the
| first check that did not.
        .globl  _dmatest_forms
_dmatest_forms:
        movem.l %d2-%d7/%a2-%a6,-(%sp)
        clr.b   0xffff8901.w

        | 1: move.b to and from abs.w
        moveq   #1,%d7
        move.b  #0x21,%d0
        move.b  %d0,0xffff8905.w
        move.b  0xffff8905.w,%d1
        cmp.b   #0x21,%d1
        bne     forms_fail

        | 2: immediate to abs.w
        moveq   #2,%d7
        move.b  #0x5A,0xffff8905.w
        move.b  0xffff8905.w,%d1
        cmp.b   #0x5A,%d1
        bne     forms_fail

        | 3: (a0)
        moveq   #3,%d7
        lea     0xffff8905.w,%a0
        move.b  #0x31,%d0
        move.b  %d0,(%a0)
        cmp.l   #0xffff8905,%a0
        bne     forms_fail
        move.b  0xffff8905.w,%d1
        cmp.b   #0x31,%d1
        bne     forms_fail

        | 4: (a0)+ write
        moveq   #4,%d7
        lea     0xffff8905.w,%a0
        move.b  #0x32,%d0
        move.b  %d0,(%a0)+
        cmp.l   #0xffff8906,%a0
        bne     forms_fail
        move.b  0xffff8905.w,%d1
        cmp.b   #0x32,%d1
        bne     forms_fail

        | 5: -(a0) write, where IR is already the next opcode
        moveq   #5,%d7
        lea     0xffff8906.w,%a0
        move.b  #0x33,%d0
        move.b  %d0,-(%a0)
        cmp.l   #0xffff8905,%a0
        bne     forms_fail
        move.b  0xffff8905.w,%d1
        cmp.b   #0x33,%d1
        bne     forms_fail

        | 6: move.l to -(a0), which writes the low word first
        moveq   #6,%d7
        lea     0xffff8906.w,%a0
        move.l  #0x00230045,%d0
        move.l  %d0,-(%a0)
        cmp.l   #0xffff8902,%a0
        bne     forms_fail
        move.b  0xffff8903.w,%d1
        cmp.b   #0x23,%d1
        bne     forms_fail
        move.b  0xffff8905.w,%d1
        cmp.b   #0x45,%d1
        bne     forms_fail

        | 7: move.w (a0)+, which has stepped An by the time it faults
        moveq   #7,%d7
        lea     0xffff8904.w,%a0
        moveq   #-1,%d1
        move.w  (%a0)+,%d1
        cmp.l   #0xffff8906,%a0
        bne     forms_fail
        cmp.l   #0xffffff45,%d1         | the byte between reads $FF
        bne     forms_fail

        | 8: move.b -(a0)
        moveq   #8,%d7
        lea     0xffff8906.w,%a0
        move.b  -(%a0),%d1
        cmp.l   #0xffff8905,%a0
        bne     forms_fail
        cmp.b   #0x45,%d1
        bne     forms_fail

        | 9: move.l (a0)+
        moveq   #9,%d7
        lea     0xffff8902.w,%a0
        move.l  (%a0)+,%d1
        cmp.l   #0xffff8906,%a0
        bne     forms_fail
        cmp.l   #0xff23ff45,%d1
        bne     forms_fail

        | 10: move.l -(a0)
        moveq   #10,%d7
        lea     0xffff8906.w,%a0
        move.l  -(%a0),%d1
        cmp.l   #0xffff8902,%a0
        bne     forms_fail
        cmp.l   #0xff23ff45,%d1
        bne     forms_fail

        | 11: d16(a0), both ways
        moveq   #11,%d7
        lea     0xffff8900.w,%a0
        move.b  #0x36,%d0
        move.b  %d0,5(%a0)
        moveq   #0,%d1
        move.b  5(%a0),%d1
        cmp.l   #0x36,%d1
        bne     forms_fail

        | 12: memory to the window through (a1)+, and back
        moveq   #12,%d7
        lea     forms_scratch,%a1
        move.b  #0x37,(%a1)
        move.b  (%a1)+,0xffff8905.w
        cmp.l   #forms_scratch+1,%a1
        bne     forms_fail
        move.b  0xffff8905.w,%d1
        cmp.b   #0x37,%d1
        bne     forms_fail
        clr.b   (%a1)
        move.b  0xffff8905.w,(%a1)+
        cmp.l   #forms_scratch+2,%a1
        bne     forms_fail
        cmp.b   #0x37,forms_scratch+1
        bne     forms_fail

        | 13: movep.l, both ways (control gets 0, so nothing starts)
        moveq   #13,%d7
        lea     0xffff8900.w,%a0
        move.l  #0x00121314,%d0
        movep.l %d0,1(%a0)
        movep.l 3(%a0),%d1
        cmp.l   #0x12131412,%d1         | the counter reads as start
        bne     forms_fail

        | 14: movep.w
        moveq   #14,%d7
        move.w  #0x2526,%d0
        movep.w %d0,3(%a0)
        moveq   #0,%d1
        movep.w 3(%a0),%d1
        cmp.l   #0x2526,%d1
        bne     forms_fail

        | 15: bit operations
        moveq   #15,%d7
        move.b  #0x10,0xffff8905.w
        bset    #1,0xffff8905.w
        bne     forms_fail              | Z: the bit was clear
        bclr    #4,0xffff8905.w
        beq     forms_fail              | Z clear: it was set
        btst    #1,0xffff8905.w
        beq     forms_fail
        bchg    #7,0xffff8905.w
        moveq   #2,%d2
        bset    %d2,0xffff8905.w
        move.b  0xffff8905.w,%d1
        cmp.b   #0x86,%d1
        bne     forms_fail

        | 16: compare, test and clear
        moveq   #16,%d7
        move.b  #0x86,%d0
        cmp.b   0xffff8905.w,%d0
        bne     forms_fail
        cmpi.b  #0x86,0xffff8905.w
        bne     forms_fail
        tst.b   0xffff8905.w
        bpl     forms_fail
        clr.b   0xffff8905.w
        bne     forms_fail
        tst.b   0xffff8905.w
        bne     forms_fail

        | 17: an extension word equal to the opcode (31FC 31FC 8904)
        moveq   #17,%d7
        move.w  #0x31FC,0xffff8904.w
        move.b  0xffff8905.w,%d1
        cmp.b   #0xFC,%d1
        bne     forms_fail

        | 18: long immediate to abs.w, and abs.l
        moveq   #18,%d7
        move.l  #0x00560078,0xffff8902.w
        move.b  0xffff8903.w,%d1
        cmp.b   #0x16,%d1               | masked to 4 MB
        bne     forms_fail
        move.b  0xffff8905.w,%d1
        cmp.b   #0x78,%d1
        bne     forms_fail
        move.b  #0x39,%d0
        move.b  %d0,0x00ff8905
        move.b  0x00ff8905,%d1
        cmp.b   #0x39,%d1
        bne     forms_fail

        moveq   #0,%d7
forms_fail:
        move.l  %d7,%d0
        movem.l (%sp)+,%d2-%d7/%a2-%a6
        rts

| long dmatest_tryUnsupported(void)
|
| A store through d8(An,Xn), which the emulator does not decode: it logs
| it and passes the bus error on, to dmatest_recover when the test has
| put that in its XBRA chain. 1 if it got there, 0 if the store simply
| worked.
        .globl  _dmatest_tryUnsupported
_dmatest_tryUnsupported:
        movem.l %d2-%d7/%a2-%a6,-(%sp)
        move.l  %sp,recover_sp
        lea     0xffff8900.w,%a0
        moveq   #5,%d1
        moveq   #0,%d0
        move.b  %d0,0(%a0,%d1.w)
        moveq   #0,%d0
        bra.s   1f
        .globl  _dmatest_recover
_dmatest_recover:
        move.l  recover_sp,%sp
        moveq   #1,%d0
1:      movem.l (%sp)+,%d2-%d7/%a2-%a6
        rts

| Timer A handler: count, end of interrupt, return.
        .globl  _dmatest_taHandler
_dmatest_taHandler:
        addq.l  #1,_taCount
        move.b  #0xDF,0xfffffa0f.w
        rte

| long dmatest_spin(long ticks)
|
| Loop passes in that many 200 Hz ticks, from a tick edge: the CPU time
| left over by whatever interrupts are running.
        .globl  _dmatest_spin
_dmatest_spin:
        move.l  4(%sp),%d1
        moveq   #0,%d0
        move.l  0x4ba.w,%a0
1:      cmp.l   0x4ba.w,%a0
        beq.s   1b
        move.l  0x4ba.w,%a0
        add.l   %d1,%a0
2:      addq.l  #1,%d0
        cmp.l   0x4ba.w,%a0
        bhi.s   2b
        rts

| long dmatest_writes(long n), long dmatest_reads(long n)
|
| Ticks taken by n byte writes to, or reads of, the DMA sound registers.
        .globl  _dmatest_writes
_dmatest_writes:
        move.l  4(%sp),%d1
        move.l  0x4ba.w,%a1
1:      move.b  %d0,0xffff8905.w
        subq.l  #1,%d1
        bne.s   1b
        move.l  0x4ba.w,%d0
        sub.l   %a1,%d0
        rts

        .globl  _dmatest_reads
_dmatest_reads:
        move.l  4(%sp),%d1
        move.l  0x4ba.w,%a1
1:      move.b  0xffff890d.w,%d0
        subq.l  #1,%d1
        bne.s   1b
        move.l  0x4ba.w,%d0
        sub.l   %a1,%d0
        rts

| long dmatest_bareFaults(long n)
|
| Ticks taken by n byte writes to $FF8905 through a bus error handler
| that does nothing but resume after the write: what a bus error costs
| before any decoding, on a machine where that address faults.
        .globl  _dmatest_bareFaults
_dmatest_bareFaults:
        move.l  4(%sp),%d1
        move.w  %sr,-(%sp)
        or.w    #0x0700,%sr
        move.l  0x8.w,-(%sp)
        move.l  #bare_handler,0x8.w
        move.w  4(%sp),%sr              | interrupts back on for the timing
        move.l  0x4ba.w,%a1
1:      move.b  %d0,0xffff8905.w
        subq.l  #1,%d1
        bne.s   1b
        move.l  0x4ba.w,%d0
        sub.l   %a1,%d0
        or.w    #0x0700,%sr
        move.l  (%sp)+,0x8.w
        move.w  (%sp)+,%sr
        rts
bare_handler:
        addq.l  #8,%sp                  | the stacked PC is already past it
        rte

        .bss
        .even
recover_sp:
        .space  4
forms_scratch:
        .space  4
