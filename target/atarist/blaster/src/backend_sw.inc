| Copyright (C) 2026 Neil Rackett
| SPDX-License-Identifier: GPL-3.0-or-later

| Software backend data plane, included by replay.S.
|
| BACKEND_OUT takes this tick's sample in d0.w, as a raw byte 0-255
| (the two's complement value as stored), and sets the three YM channel
| volumes from sw_ymtab, which backend_sw.c builds: 16 bytes a level,
| three longs of the form $0R00VV00 that select register R and write V
| in one move each. It clobbers d0 and a0.
|
| Feed and fetch are one step here: the YM gets this tick's sample. A
| pipelined backend would write what it fetched for the previous tick.

        .macro  BACKEND_OUT
        lsl.w   #4,%d0
        lea     _sw_ymtab,%a0
        add.w   %d0,%a0
        move.l  (%a0)+,0xFFFF8800.w
        move.l  (%a0)+,0xFFFF8800.w
        move.l  (%a0),0xFFFF8800.w
        .endm
