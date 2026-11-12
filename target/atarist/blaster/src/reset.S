| Copyright (C) 2026 Neil Rackett
| SPDX-License-Identifier: GPL-3.0-or-later

| Reset handler, installed only when the cookie jar is ours.
|
| TOS before 1.06 has no cookie jar and does not clear _p_cookies at a
| warm reset, so a jar this program made would be left pointing into
| memory the reset has freed. TOS calls resvector, when resvalid holds
| the magic, with the return address in a6. This empties _p_cookies,
| puts resvalid and resvector back as they were before us, and passes
| the reset on to whoever had it, or returns through a6.

        .text
        .even

        .ascii  "XBRA"
        .ascii  "SBLA"
        .globl  _reset_oldVector
_reset_oldVector:
        .long   0
        .globl  _reset_handler
_reset_handler:
        clr.l   0x5A0.w
        move.l  _reset_oldValid(%pc),0x426.w
        move.l  _reset_oldVector(%pc),0x42A.w
        cmp.l   #0x31415926,0x426.w
        bne.s   1f
        move.l  0x42A.w,%a0
        jmp     (%a0)
1:      jmp     (%a6)

        .globl  _reset_oldValid
_reset_oldValid:
        .long   0
