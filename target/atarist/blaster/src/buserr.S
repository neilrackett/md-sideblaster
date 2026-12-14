| Copyright (C) 2026 Neil Rackett
| SPDX-License-Identifier: GPL-3.0-or-later

| Bus error ($8) entry.
|
| The 68000's group 0 frame: SSW at 0, access address at 2, IR at 6,
| SR at 8, PC at 10. A supervisor data access (FC 5) in the DMA sound
| window goes to decode_fault; anything else is passed on untouched. A
| user-mode access is passed on too: it faults on a real STE as well.
| I/N is deliberately not looked at, because the 68000 can set it on a
| data fault when a trace is pending.

#include "blaster_emu.h"

        .text
        .even

        .ascii  "XBRA"
        .ascii  "SBLA"
        .globl  _buserr_old
_buserr_old:
        .long   0
        .globl  _buserr_entry
_buserr_entry:
        move.l  %d0,-(%sp)
        move.w  4(%sp),%d0              | SSW
        and.w   #7,%d0
        cmp.w   #5,%d0
        bne.s   chain_d0
        move.l  6(%sp),%d0              | access address
        and.l   #0xFFFFFF,%d0
        cmp.l   #DMA_FIRST,%d0
        bcs.s   chain_d0
        cmp.l   #DMA_LAST,%d0
        bhi.s   chain_d0
        move.l  (%sp)+,%d0

        movem.l %d0-%d7/%a0-%a6,-(%sp)  | with the frame: struct berr_ctx
        lea     74(%sp),%a0             | A7 as it was at the fault
        move.l  %a0,-(%sp)
        pea     4(%sp)
        jsr     _decode_fault
        addq.l  #8,%sp
        tst.l   %d0
        bne.s   chain_regs
        movem.l (%sp)+,%d0-%d7/%a0-%a6
        addq.l  #8,%sp                  | drop SSW, access address and IR
        rte

chain_regs:
        movem.l (%sp)+,%d0-%d7/%a0-%a6
        bra.s   chain
chain_d0:
        move.l  (%sp)+,%d0
        addq.l  #1,_blaster_stats+4     | chained
chain:
        move.l  _buserr_old(%pc),-(%sp)
        rts

| long buserr_probe(volatile void *addr)
|
| 1 if a byte can be read at addr, 0 if reading it bus-errors. From
| supervisor mode, before buserr_entry is installed.
        .globl  _buserr_probe
_buserr_probe:
        move.l  4(%sp),%a0
        move.w  %sr,-(%sp)
        or.w    #0x0700,%sr
        move.l  0x8.w,%a1
        move.l  %sp,%d1
        move.l  #probe_fault,0x8.w
        moveq   #0,%d0
        tst.b   (%a0)
        moveq   #1,%d0
probe_fault:
        move.l  %d1,%sp
        move.l  %a1,0x8.w
        move.w  (%sp)+,%sr
        rts
