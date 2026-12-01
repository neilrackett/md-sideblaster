| Copyright (C) 2026 Neil Rackett
| SPDX-License-Identifier: GPL-3.0-or-later

| Orb's inner loops: the sphere and the dust plotted into planes 0-2 of
| a low-res screen, what they plotted erased again, and the interrupts:
| the VBL (screen flip, palette, music, the raster's start) and Timer B
| (the background's gradient, a band every few lines).
|
| A point costs table look-ups and no multiplies. Its radius is the
| frame's base plus three waves, each read from the frame's wave buffer
| at the point's own index for it (a word, already << 8, so the three
| add up as the high byte of an index). With its direction on screen as
| the low byte, that indexes the scale table: dx * 4 and dy * 160 for
| that radius and direction, so x indexes the x table (a word's mask
| and the chunk's offset) and y is already a line offset. The colour
| jumps to a routine that ORs the mask into its planes.

        .text
        .even

| struct drawArgs (main.c)
ARG_SCREEN      = 0             | the centre line of the screen being drawn
ARG_ERASE       = 4             | where the plotted offsets go
ARG_ENTRIES     = 8             | the substep's sphere entries
ARG_PHASES      = 12            | each point's three wave indexes
ARG_WAVES       = 16            | the frame's three waves, 256 words each
ARG_SCALE       = 20            | the scale table's middle
ARG_XTAB        = 24            | the x table's middle
ARG_BASE        = 28            | word: the base radius << 8
ARG_STEP        = 30            | word: the spin, in ring steps
ARG_DUST        = 32            | the dust list: (radius << 8, entry) pairs
ARG_NDUST       = 36            | word: how many

NLAT            = 16
NLON            = 36            | tables.py's
ENTRY           = 3             | bytes a sphere entry: colour, x, y
BLOCK           = 20            | bytes a colour's plotting routine

| ---------------------------------------------------------------------
| uint16_t *draw_frame(const struct drawArgs *a): plot the sphere, then
| the dust; returns the end of the erase list.
        .globl  _draw_frame
_draw_frame:
        movem.l %d2-%d7/%a2-%a6,-(%sp)
        move.l  48(%sp),%a0             | the args (11 registers saved)
        move.l  ARG_SCREEN(%a0),%a6
        move.l  ARG_ERASE(%a0),%a4
        move.l  ARG_PHASES(%a0),%a1
        move.l  ARG_WAVES(%a0),%a2
        move.l  ARG_SCALE(%a0),%a3
        move.l  ARG_XTAB(%a0),%a5
        move.w  ARG_BASE(%a0),%d7
        move.w  ARG_STEP(%a0),%d0
        move.l  ARG_DUST(%a0),-(%sp)    | for later
        move.w  ARG_NDUST(%a0),-(%sp)
        move.l  ARG_ENTRIES(%a0),%a0

        moveq   #0,%d5                  | the jump index's high byte stays 0
        move.w  %d0,-(%sp)
        moveq   #NLAT-1,%d2
.ring:
        move.l  %a0,-(%sp)              | this ring's first entry
        move.w  4(%sp),%d0              | the spin, in ring steps
        add.w   %d0,%a0
        add.w   %d0,%a0
        add.w   %d0,%a0                 | three bytes an entry
        moveq   #NLON-1,%d1
        sub.w   %d0,%d1                 | NLON - spin points from the spin on
        bsr     points
        move.l  (%sp),%a0
        move.w  4(%sp),%d1
        subq.w  #1,%d1                  | then the spin's from the start
        bmi.s   .ring_done
        bsr     points
.ring_done:
        move.l  (%sp)+,%a0
        lea     NLON*ENTRY(%a0),%a0
        dbf     %d2,.ring
        addq.l  #2,%sp

        | The dust: (radius << 8, entry) pairs, no waves.
        move.w  (%sp)+,%d2
        move.l  (%sp)+,%a1
        subq.w  #1,%d2
        bmi.s   .done
.dust:
        move.w  (%a1)+,%d3
        move.l  (%a1)+,%a0
        moveq   #0,%d1                  | one point
        bsr     plot
        dbf     %d2,.dust
.done:
        move.l  %a4,%d0
        movem.l (%sp)+,%d2-%d7/%a2-%a6
        rts

| points: d1 + 1 points from a0, with their waves from a1.
points:
        move.w  %d7,%d3
        move.w  (%a1)+,%d0
        add.w   (%a2,%d0.w),%d3
        move.w  (%a1)+,%d0
        add.w   (%a2,%d0.w),%d3
        move.w  (%a1)+,%d0
        add.w   (%a2,%d0.w),%d3         | (base + the waves) << 8
| plot: one point at a0, radius << 8 in d3; then dbf d1 back to points.
plot:
        move.b  (%a0)+,%d5              | colour * BLOCK
        move.b  (%a0)+,%d3              | x direction
        move.w  %d3,%d4
        add.w   %d4,%d4
        add.w   %d4,%d4
        move.w  (%a3,%d4.w),%d4         | dx * 4
        move.b  (%a0)+,%d3              | y direction
        add.w   %d3,%d3
        add.w   %d3,%d3
        move.w  2(%a3,%d3.w),%d6        | dy * 160
        move.l  (%a5,%d4.w),%d4         | mask << 16 | the chunk's offset
        add.w   %d4,%d6
        swap    %d4
        move.w  %d6,(%a4)+
        jmp     .col(%pc,%d5.w)
.col:
        | 0: nothing
        dbf     %d1,points
        rts
        .fill   BLOCK-6,1,0
        | 1: plane 0
        or.w    %d4,0(%a6,%d6.w)
        dbf     %d1,points
        rts
        .fill   BLOCK-10,1,0
        | 2: plane 1
        or.w    %d4,2(%a6,%d6.w)
        dbf     %d1,points
        rts
        .fill   BLOCK-10,1,0
        | 3: planes 0, 1
        or.w    %d4,0(%a6,%d6.w)
        or.w    %d4,2(%a6,%d6.w)
        dbf     %d1,points
        rts
        .fill   BLOCK-14,1,0
        | 4: plane 2
        or.w    %d4,4(%a6,%d6.w)
        dbf     %d1,points
        rts
        .fill   BLOCK-10,1,0
        | 5: planes 0, 2
        or.w    %d4,0(%a6,%d6.w)
        or.w    %d4,4(%a6,%d6.w)
        dbf     %d1,points
        rts
        .fill   BLOCK-14,1,0
        | 6: planes 1, 2
        or.w    %d4,2(%a6,%d6.w)
        or.w    %d4,4(%a6,%d6.w)
        dbf     %d1,points
        rts
        .fill   BLOCK-14,1,0
        | 7: planes 0, 1, 2
        or.w    %d4,0(%a6,%d6.w)
        or.w    %d4,2(%a6,%d6.w)
        or.w    %d4,4(%a6,%d6.w)
        dbf     %d1,points
        rts

| ---------------------------------------------------------------------
| void copy_wave(int16_t *to, const int16_t *from): 256 words, a wave
| for the frame, 32 bytes a MOVEM.
        .globl  _copy_wave
_copy_wave:
        movem.l 4(%sp),%a0-%a1
        movem.l %d2-%d7/%a2,-(%sp)      | the caller's: C keeps them
        moveq   #15,%d0
.cw:
        movem.l (%a1)+,%d1-%d7/%a2
        movem.l %d1-%d7/%a2,(%a0)
        lea     32(%a0),%a0
        dbf     %d0,.cw
        movem.l (%sp)+,%d2-%d7/%a2
        rts

| ---------------------------------------------------------------------
| void erase_points(uint8_t *screen, uint16_t *from, uint16_t *to):
| clear planes 0-2 of every chunk a point was plotted in. a2 is the
| caller's (C keeps d2-d7/a2-a6 across a call), so it is saved.
        .globl  _erase_points
_erase_points:
        move.l  %a2,-(%sp)
        movem.l 8(%sp),%a0-%a2
        moveq   #0,%d1
        bra.s   .e_test
.e_loop:
        move.w  (%a1)+,%d0
        move.l  %d1,0(%a0,%d0.w)
        move.w  %d1,4(%a0,%d0.w)
.e_test:
        cmp.l   %a2,%a1
        bcs.s   .e_loop
        move.l  (%sp)+,%a2
        rts

| ---------------------------------------------------------------------
| void tt_copy(const uint8_t *from, uint8_t *to, long rows, long groups):
| a TT's frame. The dots are drawn into a shadow laid out as an ST's
| (8-byte groups, 160-byte rows), so draw_frame and its tables serve
| both; this puts the shadow's three dot planes into TT Low's 8-plane
| page (16-byte groups, 320-byte lines), each row on two lines, so its
| pixels are square. The page's planes 3-7, the background, are left.
        .globl  _tt_copy
_tt_copy:
        movem.l %d2-%d4,-(%sp)
        movem.l 16(%sp),%a0-%a1
        move.l  24(%sp),%d2
        move.l  28(%sp),%d3
        subq.w  #1,%d2
        subq.w  #1,%d3
.tc_row:
        move.l  %a0,-(%sp)
        move.l  %a1,-(%sp)
        move.w  %d3,%d4
.tc_group:
        move.l  (%a0)+,%d0              | planes 0 and 1
        move.w  (%a0)+,%d1              | plane 2
        addq.l  #2,%a0
        move.l  %d0,(%a1)
        move.w  %d1,4(%a1)
        move.l  %d0,320(%a1)            | and the line below
        move.w  %d1,324(%a1)
        lea     16(%a1),%a1
        dbf     %d4,.tc_group
        move.l  (%sp)+,%a1
        move.l  (%sp)+,%a0
        lea     160(%a0),%a0
        lea     640(%a1),%a1
        dbf     %d2,.tc_row
        movem.l (%sp)+,%d2-%d4
        rts

| ---------------------------------------------------------------------
| The VBL: show the screen main asked for, set the frame's palette,
| start the raster, tick the music, then whatever was there before.

VIDEO_HI        = 0xFFFF8201
VIDEO_MID       = 0xFFFF8203
VIDEO_LO        = 0xFFFF820D
PALETTE         = 0xFFFF8240
TT_PALETTE      = 0xFFFF8400        | 256 words, plain 4-bit RGB
MFP_IERA        = 0xFFFFFA07
MFP_ISRA        = 0xFFFFFA0F
MFP_IMRA        = 0xFFFFFA13
MFP_TBCR        = 0xFFFFFA1B
MFP_TBDR        = 0xFFFFFA21
BAND_LINES      = 4

        .globl  _vbl_old, _vbl_handler, _vbl_screen, _vbl_count
        .globl  _vbl_palette, _vbl_bands, _vbl_ste, _vbl_flipped
        .globl  _vbl_tt, _vbl_ttpal
        .even
_vbl_old:       .long   0
_vbl_screen:    .long   0       | set by main: shown from the next frame
_vbl_count:     .long   0       | frames
_vbl_flipped:   .long   0       | _vbl_count when the last one was taken
_vbl_bands:     .long   0       | colour 0 and 8 a band, 2 words each
_vbl_palette:   .space  32      | the frame's 16 colours
_vbl_ste:       .word   0       | set: the low byte of the base exists
_vbl_tt:        .word   0       | set: a TT in TT Low, its 256 colours
_vbl_ttpal:     .long   0       | and the frame's 256 of them
band_ptr:       .long   0

_vbl_handler:
        movem.l %d0-%d1/%a0-%a1,-(%sp)
        addq.l  #1,_vbl_count
        move.l  _vbl_screen,%d0
        beq.s   .v_noflip
        clr.l   _vbl_screen
        move.l  _vbl_count,_vbl_flipped | the old screen is off from the next
        tst.w   _vbl_ste
        beq.s   .v_st
        move.b  %d0,VIDEO_LO.w          | STE on: the base's low byte
.v_st:
        lsr.l   #8,%d0
        move.b  %d0,VIDEO_MID.w
        lsr.w   #8,%d0
        move.b  %d0,VIDEO_HI.w
.v_noflip:
        tst.w   _vbl_tt
        beq.s   .v_stpal
        | A TT in TT Low: the whole palette, and no raster, as the
        | background's gradient is in its pixels.
        move.l  _vbl_ttpal,%a0
        lea     TT_PALETTE.w,%a1
        moveq   #127,%d0
.v_ttpal:
        move.l  (%a0)+,(%a1)+
        dbf     %d0,.v_ttpal
        bra.s   .v_music
.v_stpal:
        lea     _vbl_palette,%a0
        lea     PALETTE.w,%a1
        moveq   #7,%d0
.v_pal:
        move.l  (%a0)+,(%a1)+
        dbf     %d0,.v_pal
        | the raster: band 0's colours now, then Timer B every few lines
        move.l  _vbl_bands,%a0
        move.w  (%a0)+,PALETTE.w
        move.w  (%a0)+,PALETTE+16.w
        move.l  %a0,band_ptr
        clr.b   MFP_TBCR.w
        move.b  #BAND_LINES,MFP_TBDR.w
        move.b  #8,MFP_TBCR.w           | event count: display-enable ends
.v_music:
        jsr     _music_tick
        movem.l (%sp)+,%d0-%d1/%a0-%a1
        move.l  _vbl_old,-(%sp)
        rts

        .globl  _timerb_handler
_timerb_handler:
        move.l  %a0,-(%sp)
        move.l  band_ptr,%a0
        move.w  (%a0)+,PALETTE.w
        move.w  (%a0)+,PALETTE+16.w
        move.l  %a0,band_ptr
        move.l  (%sp)+,%a0
        bclr    #0,MFP_ISRA.w           | TOS's MFP needs the end of service
        rte
