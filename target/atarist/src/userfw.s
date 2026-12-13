;
; Copyright (C) 2026 Neil Rackett
; SPDX-License-Identifier: GPL-3.0-or-later
;

; Sidepad user firmware: inject the BT controller as Atari ST joystick 1, and
; (when mouse mode is on) the right stick as the GEM mouse via the IKBD mousevec.
;
; Called once (via main.s rom_function) when the RP raises CMD_START.
;
; Mechanism
; ---------
; The RP writes a packed controller state byte to shared-variable slot 3
; every loop (bit0=Up, bit1=Down, bit2=Left, bit3=Right, bit6=Fire - the standard
; IKBD encoding, confirmed on hardware via JOYMOUT). A handler hooked onto the VBL autovector
; ($70) watches that byte and, when it changes, synthesises a TOS joystick packet
; [$FF, joy0, joy1] (our state in the joy1 byte) and calls the system joyvec. The
; real joyvec is left in place, so a physical joystick on port 1 keeps working
; alongside the controller — whichever one is moved drives joystick 1.
;
; Why hook $70 and not _vblqueue
; ------------------------------
; A free _vblqueue slot works during boot but GEM reclaims it for its own VBL
; routines when the desktop loads, silently de-linking us. The $70 autovector is
; the OS's VBL entry point and GEM does not replace it (it only adds/removes
; _vblqueue entries, which the $70 handler walks), so a hook there survives into
; the desktop. We chain to the saved original so the OS VBL processing still runs.
;
; VBL vs ETV hook (selectable at install time)
; --------------------------------------------
; The RP publishes a hook-mode flag to shared-var slot 6 (HOOK_FLAG_ADDR) before
; the installer runs: 0 = VBL, 1 = ETV. VBL ($70) fires every vsync (50, 60 or
; 71 Hz with the display). ETV (etv_timer, $400) is a TOS subroutine vector,
; and the default: it survives programs that replace the VBL vector. TOS calls
; it from the MFP Timer C interrupt, but only on every fourth of Timer C's
; 200 Hz ticks, so 50 Hz, the IKBD's own rate, and the ETV entry injects on
; every call. (It once divided by four again on the belief that etv_timer ran
; at 200 Hz, which left ETV mode injecting at 12.5 Hz. Measured under TOS
; 1.62, 2.06 and EmuTOS: 50 Hz.) Both entries share one injection routine and
; the same `push orig; rts` chain, valid for the $70 autovector (the saved
; original rte's the interrupt frame) and the $400 subroutine (the saved original
; rts's back to TOS' MFP ISR, which rte's).
;
;
; Xpad rumble
; -----------
; A game asks for rumble by writing levels into an XPAD_REQ area and bumping
; its seq. The block lives in the read-only cartridge window, so the request
; area cannot: it is res_req, inside the RAM block below. The installer sends
; its address to the RP (APP_XPAD_REQ_ADDR) and waits to see it come back as
; the block's req pointer before it puts the cookie in, so no consumer can
; find the block without it. From then on the resident hook forwards all four
; pads' levels as one APP_XPAD_RUMBLE frame when seq moves, and again every
; RQ_KEEPALIVE (200 ms) while any motor is on. The RP stops a pad whose frames
; stop arriving, which is what keeps an ST reset, or a game that unhooks us,
; from leaving a motor running. See rp/src/include/rumble.h.
;
; Frames go to the RP the way the terminal's send_sync sends them, as reads
; in ROM3 whose low address bits are the data, but nothing is waited for:
; this runs in an interrupt, and the next frame repairs a lost one.
;
; Why copy to RAM
; ---------------
; The whole cartridge region ($FA0000-$FAFFFF) is emulated read-only to the
; ST: code can be fetched/read from it, but stores bus-error. The resident
; handler needs writable state (saved joyvec, previous sample, packet
; buffer), so the installer Malloc's a RAM block and copies the resident,
; position-independent handler into it. Reads of the shared region (the
; controller byte) still work, so the handler reads slot 3 in place.

    section text

GEMDOS_Malloc       equ 72          ; trap #1
GEMDOS_Mxalloc      equ 68          ; trap #1: TOS 2 on
GEMDOS_Mfree        equ 73          ; trap #1
GEMDOS_Mshrink      equ 74          ; trap #1
GEMDOS_Pexec        equ 75          ; trap #1
GEMDOS_Super        equ 32          ; trap #1
GEMDOS_Pterm0       equ 0           ; trap #1
EXEC_OS             equ $4FE        ; .l  the shell TOS starts after AUTO
ROM4_BASE           equ $FA0000     ; where the cartridge image is seen
TL_KEEP             equ 256+1024    ; test_launch: its basepage and stack
EINVFN              equ -32         ; a GEMDOS function this TOS lacks
XBIOS_Kbdvbase      equ 34          ; trap #14 -> KBDVECS pointer in d0
KBDVECS_JOYVEC_OFF  equ 24          ; joyvec field within KBDVECS (offset 24!)
KBDVECS_MOUSEVEC_OFF equ 16         ; mousevec field within KBDVECS
VBL_VECTOR          equ $70         ; .l  level-4 (VBL) autovector
ETV_TIMER_VECTOR    equ $400        ; .l  etv_timer subroutine vector (every 4th Timer C tick, 50 Hz)
BT_JOY_BYTE         equ $FA201F     ; LSB of shared-var slot 3 (RP writes it)
HOOK_FLAG_ADDR      equ $FA202B     ; LSB of shared-var slot 6: 0 = VBL ($70), 1 = ETV ($400)
XPAD_FLAG_ADDR      equ $FA2033     ; LSB of shared-var slot 8: 1 = publish the Xpad cookie
; The firmware's built-in hardware tests (rp/src/include/selftest.h).
SELFTEST_FLAG_ADDR  equ $FA2037     ; LSB of shared-var slot 9: 1 = run them
SELFTEST_ADDR       equ $FA6800     ; ROM4 + SELFTEST_OFFSET: the programs
; Mouse packet in shared-var slot 5 ($FA2024), one byte each (RP writes them).
; move.l reads the slot big-endian, so byte0 is at the lowest address:
BT_MOUSE_ENABLED    equ $FA2024     ; mouse mode on (1) / off (0)
BT_MOUSE_BTN        equ $FA2025     ; IKBD button bits (bit1 = left button / R3)
BT_MOUSE_DX         equ $FA2026     ; signed per-frame dx
BT_MOUSE_DY         equ $FA2027     ; signed per-frame dy

; ROM3 commands to the RP, for Xpad rumble. Must match APP_XPAD_* in
; rp/src/emul.c, which describes the payloads; well clear of the terminal's
; 0 (ESC) and 1 (keystroke).
APP_XPAD_REQ_ADDR   equ $5850       ; payload: XPAD_REQ address, low word first
APP_XPAD_RUMBLE     equ $5851       ; payload: four words, lo << 8 | hi per pad
ROM3_CMD_ADDR       equ $FB8000     ; middle of ROM3: (a0,dN.w) reaches all 64 KB
CMD_HEADER          equ $ABCD       ; starts every command, as in main.s
FRCLOCK             equ $466        ; _frclock: VBLs since boot (supervisor)
HZ200               equ $4BA        ; _hz_200: 5 ms ticks since boot (supervisor)

; Rumble timing is measured on _hz_200, not in hook ticks: the hook runs at
; the display's rate on VBL (50, 60 or 71 Hz) and at etv_timer's 50 Hz on
; ETV, and the RP's timeout is in real time.
RQ_MIN_GAP          equ 6           ; 30 ms between two different frames
RQ_KEEPALIVE        equ 40          ; 200 ms between keepalives
HS_FRAMES           equ 50          ; frames to wait for the RP (~1 s)
HS_RESEND           equ 8           ; resend the address every 8 frames (2^n)
HS_SPIN             equ 4000        ; cap on one frame's wait, ~15 ms at 8 MHz

; Xpad block, published by the RP into APP_FREE. Must match
; XPADSTATE_ST_BLOCK in rp/src/include/xpadstate.h.
; XPAD_COOKIE, XPAD_JAR and the rest of the ABI come from the xpad
; submodule, generated from xpad.h by `make inc` there, so they cannot
; be transcribed wrongly here. See the -I in the Makefile.
;
; Consumers do not read it there. The cookie points at res_block, a copy in
; the resident's RAM that do_xpad brings up to date on every tick, so a game
; reads ST RAM, as it does from COMpad, and never the cartridge port.
; Flashback froze on real hardware when it was skipped with a pad reading
; the window directly, under VBL and ETV, at 8 MHz with no cache, with four
; pads and in an older single-pad release; it never did in Hatari, and never with COMpad.
; With no RAM block (Malloc failed) the cookie points at the window.
    include "xpad.inc"

; MD/SideBlaster's OPL2 and OPL3. The RP renders it on core 1 into a
; ring in the window; the hook copies it into a RAM buffer the STE's DMA
; loops over, sends the register writes a program has queued, and tells
; the RP how far it has read and what is being heard, which is what paces
; the RP and times the writes. These must match rp/src/include/sound.h
; and sbstream.h.
SB_HEADER           equ $FA2400     ; SOUND_HEADER_OFFSET
SB_HDR_MAGIC        equ 0           ; word: SB_MAGIC once core 1 is running
SB_HDR_WRITE        equ 4           ; word: ring offset rendered up to
SB_MAGIC            equ $5342       ; 'SB'
SB_LEVELS           equ $FA2500     ; SOUND_LEVELS_OFFSET: 16 records of 32
SB_RING             equ $FA2800     ; SOUND_RING_OFFSET
SB_RING_SIZE        equ $4000       ; SOUND_RING_SIZE
APP_SB_STREAM       equ $5852       ; the tick's frame: see sb_send
SB_DMA_SIZE         equ 4096        ; SOUND_DMA_BYTES: 82 ms of stereo
SB_DMA_MODE         equ $02         ; stereo, 25,033 Hz
SB_Q_SIZE           equ 4096        ; the write queue, in bytes (a power of 2)
SB_FRAME_MAX        equ 900         ; events a frame, at most (RP: 1018)
SB_DMA_HZ           equ 25033       ; the DMA's rate, and the RP's chip's
SB_YM_HZ            equ 200         ; notes: register sets a second (_hz_200)
SB_YM_BYTES         equ 16          ; a YM ring frame: registers 0-10, padding
SB_STREAM_BYTES     equ 16          ; a stream ring frame: $08 0 a 0 $09 0 b 0
                                    ; $0A 0 c 0, and four spare
SB_STREAM_MIN       equ 2410        ; Timer A at /4: data 255
SB_STREAM_MAX       equ 19820       ; data 31
SB_STREAM_DEF       equ 8000        ; a stream's rate when the program says 0
TA_CLOCK            equ 614400      ; the MFP's 2.4576 MHz, /4
SB_US_FRAMES        equ 1641        ; samples a microsecond, 16.16: 25033/1e6
; The outputs (sound.h SOUND_OUT_*, blaster.h BLASTER_OUT_*).
SBO_AUTO            equ 0
SBO_DMA             equ 1
SBO_YM              equ 2
SBO_STREAM          equ 3
YM_SELECT           equ $FFFF8800
MFP_IERA            equ $FFFFFA07
MFP_IPRA            equ $FFFFFA0B
MFP_ISRA            equ $FFFFFA0F
MFP_IMRA            equ $FFFFFA13
MFP_TACR            equ $FFFFFA19
MFP_TADR            equ $FFFFFA1F
VEC_TIMERA          equ $134
RESVALID            equ $426
RESVECTOR           equ $42A
RESMAGIC            equ $31415926
JAR_PAIRS           equ 16          ; the jar we make where TOS has none
; The stream's control words (sbstream.h); a write is reg << 8 | value.
SBE_BANK0           equ 1
SBE_BANK1           equ 2
SBE_DELAY           equ 3           ; then a word: frames
SBE_RESET           equ 4
SYSBASE             equ $4F2        ; _sysbase: the OS header
OSH_P_RUN           equ $28         ; its pointer to the current basepage
BP_PARENT           equ $24         ; a basepage's parent's
SND_COOKIE          equ '_SND'
SND_DMA8            equ 1           ; _SND bit: 8-bit DMA sound
SBLA_COOKIE         equ 'SBLA'
DMA_CTRL            equ $FFFF8901
DMA_START_H         equ $FFFF8903
DMA_START_M         equ $FFFF8905
DMA_START_L         equ $FFFF8907
DMA_CNT_H           equ $FFFF8909
DMA_CNT_M           equ $FFFF890B
DMA_CNT_L           equ $FFFF890D
DMA_END_H           equ $FFFF890F
DMA_END_M           equ $FFFF8911
DMA_END_L           equ $FFFF8913
DMA_MODE            equ $FFFF8921
P_COOKIES           equ $5A0
; A Mega STE's cache keeps copies of what the cartridge said, so reads come
; back stale and ROM3 words never reach the RP. md-devops found it on
; hardware; Hatari's cache leaves the cartridge out, so EmuMD can't show
; it. The installer and the hook turn the cache off while they work, as
; md-devops does, and put it back after.
MCH_COOKIE          equ '_MCH'
MCH_MEGASTE         equ $00010010
MSTE_CACHE          equ $FFFF8E21   ; byte: bit 0 the cache, bit 1 16 MHz

XPAD_BLOCK          equ $FA2300     ; the block itself, in the cartridge window
; xpad.inc stops at XPAD_HDR_FIXED because pointer sizes differ between
; machines; on the m68k, provider then req follow it, 4 bytes each, then
; the pads. Pinned on the RP side by _Static_asserts in xpadstate.c.
XB_PROVIDER         equ XPAD_HDR_FIXED          ; .l provider name
XB_REQ              equ (XPAD_HDR_FIXED+4)      ; .l request area
XB_PADS             equ (XPAD_HDR_FIXED+8)      ; pads_offset
XB_PADS_LEN         equ (4*XPAD_PAD_SIZE_V1)    ; one buffer: four pads
XB_SIZE             equ (XB_PADS+2*XB_PADS_LEN) ; hdr_size: both buffers
XB_NAME_LEN         equ 32                      ; XPADSTATE_PROVIDER_SIZE
; The block's req pointer, which the RP fills in from APP_XPAD_REQ_ADDR.
XPAD_REQ_PTR_ADDR   equ (XPAD_BLOCK+XB_REQ)

; -----------------------------------------------------------------------
; Installer — runs from ROM at USERFW ($FA0800). Only writes to RAM.
; -----------------------------------------------------------------------
; a3 holds the RAM block base across the trap calls: GEMDOS/XBIOS may clobber
; d0-d2/a0-a2, but preserve d3-d7/a3-a6, so a3 survives the traps below.
userfw:
    movem.l d0-d5/a0-a3, -(sp)

    ; d5: a Mega STE's cache setting, with the cache off until .uf_done
    ; puts it back (MSTE_CACHE), or -1 on any other machine. After a warm
    ; reset a Mega STE can still have it on.
    moveq   #-1, d5
    move.l  #MCH_COOKIE, d2
    bsr     find_cookie
    beq.s   .uf_mch_done
    cmp.l   #MCH_MEGASTE, (a0)
    bne.s   .uf_mch_done
    moveq   #0, d5
    move.b  MSTE_CACHE.w, d5
    bclr    #0, MSTE_CACHE.w
.uf_mch_done:

    ; A RAM block for the resident handler + its state, and the OPL's DMA
    ; buffer and write queue after it when there is to be one (d4: their
    ; size, or 0). In ST RAM, because the DMA reads only that: Mxalloc
    ; mode 0, which a TT with TT-RAM needs, and Malloc on a TOS that has
    ; no Mxalloc (EINVFN). d3 and d4 survive the traps.
    bsr     sb_wanted
    move.l  #(resident_end-resident_start), d3
    add.l   d4, d3
    clr.w   -(sp)                   ; ST RAM only
    move.l  d3, -(sp)
    move.w  #GEMDOS_Mxalloc, -(sp)
    trap    #1
    addq.l  #8, sp
    cmp.l   #EINVFN, d0
    bne.s   .uf_got
    move.l  d3, -(sp)
    move.w  #GEMDOS_Malloc, -(sp)
    trap    #1
    addq.l  #6, sp
.uf_got:
    tst.l   d0
    beq     .uf_cookie_only         ; out of memory -> no hook, no rumble
    move.l  d0, a3                  ; a3 = RAM block base (survives traps)

    ; Copy the resident code+data (in ROM) into the RAM block.
    lea     resident_start(pc), a0  ; PC in ROM -> ROM source address
    move.l  a3, a1                  ; a1 = destination
    move.w  #(resident_end-resident_start-1), d1
.uf_copy:
    move.b  (a0)+, (a1)+
    dbf     d1, .uf_copy
    tst.l   d5
    bmi.s   .uf_notmste
    st      (res_mste-resident_start)(a3)   ; the hook turns the cache off
.uf_notmste:

    tst.l   d4
    beq.s   .uf_nosb
    bsr     sb_install
.uf_nosb:

    ; Save the ADDRESS of the KBDVECS joyvec slot (kbdvecs+24) into the block.
    ; The VBL handler dereferences this live each frame, so it always chains to
    ; whatever joyvec is currently installed -- a joystick reader (game, test
    ; tool) typically installs its own joyvec AFTER us, and a saved snapshot
    ; would bypass it.
    move.w  #XBIOS_Kbdvbase, -(sp)
    trap    #14
    addq.l  #2, sp                  ; d0 = KBDVECS pointer
    move.l  d0, a0
    lea     KBDVECS_JOYVEC_OFF(a0), a0
    move.l  a0, (res_joyslot-resident_start)(a3)
    ; Save the mousevec slot address too (right-stick-as-mouse). Same live-read
    ; rationale as joyvec: a reader may install its own mousevec after us.
    move.l  d0, a0
    lea     KBDVECS_MOUSEVEC_OFF(a0), a0
    move.l  a0, (res_mouseslot-resident_start)(a3)

    ; Publish the Xpad cookie, after telling the RP where our request area
    ; is: a consumer finding the block must find its req pointer filled in.
    ; Both are skipped when the RP has Xpad turned off (slot 8): it
    ; publishes no block then, so a cookie would point at empty window.
    tst.b   XPAD_FLAG_ADDR
    beq.s   .uf_hook
    bsr     req_handshake
    bsr     mirror_block
    lea     (res_block-resident_start)(a3), a0
    move.l  a0, d1                  ; the cookie points at the RAM copy
    move.l  #XPAD_COOKIE, d2
    bsr     install_cookie
.uf_hook:

    ; Hook either the VBL autovector ($70) or the etv_timer subroutine vector
    ; ($400), per the hook-mode flag the RP published to slot 6 (HOOK_FLAG_ADDR):
    ; 0 = VBL, 1 = ETV. Save the original at the chosen vector into the block; the
    ; resident chains back to it. Mask interrupts across the swap so a tick can't
    ; fire mid-update. Both vectors are supervisor-only; the installer runs
    ; supervisor at boot, so the access is legal.
    moveq   #0, d0
    move.b  HOOK_FLAG_ADDR, d0
    cmp.b   #1, d0
    beq.s   .uf_hook_etv

    ; VBL: point $70 at resident_start (block offset 0).
    move.w  sr, -(sp)
    ori.w   #$0700, sr             ; raise IPL to 7 (block interrupts)
    move.l  VBL_VECTOR.w, (orig_hook-resident_start)(a3)
    move.l  a3, VBL_VECTOR.w
    move.w  (sp)+, sr
    bra.s   .uf_exit

.uf_hook_etv:
    ; ETV: point $400 at the resident ETV entry (a known offset into the block).
    move.l  a3, d0
    add.l   #(resident_etv_start-resident_start), d0
    move.w  sr, -(sp)
    ori.w   #$0700, sr             ; raise IPL to 7 (block interrupts)
    move.l  ETV_TIMER_VECTOR.w, (orig_hook-resident_start)(a3)
    move.l  d0, ETV_TIMER_VECTOR.w
    move.w  (sp)+, sr

    ; The exit banner is printed later by main.s boot_gem (from the RP-composed
    ; shared-region string), not here -- printing from the installer would land
    ; back in the terminal print loop and be repainted over. This routine only
    ; installs the joystick hook.
    bra.s   .uf_exit

.uf_cookie_only:
    ; No RAM block, so no hook and nowhere for a request area, but the block
    ; itself is in the cartridge window and still worth publishing: req stays
    ; NULL, so no consumer is offered rumble.
    tst.b   XPAD_FLAG_ADDR
    beq.s   .uf_exit
    sub.l   a3, a3                  ; no block: no jar can be made in it
    move.l  #XPAD_BLOCK, d1         ; nowhere to copy it: the window itself
    move.l  #XPAD_COOKIE, d2
    bsr     install_cookie

.uf_exit:
    ; The hardware tests, when the RP has left them, and only with the
    ; block the OPL lives in: exec_os goes to test_launch, which runs
    ; them after AUTO and then starts TOS's shell. Not from here: TOS 2.06
    ; gives a program the boot stack's top as its supervisor stack, so
    ; its interrupts overwrite every frame between there and here, TOS's
    ; own included, and CA_INIT could not return. TOS sets exec_os afresh
    ; on every boot, before CA_INIT.
    tst.b   SELFTEST_FLAG_ADDR
    beq.s   .uf_done
    move.l  a3, d0
    beq.s   .uf_done
    move.l  EXEC_OS.w, (res_exec_os-resident_start)(a3)
    lea     (res_exec-resident_start)(a3), a0
    move.l  a0, EXEC_OS.w
.uf_done:
    tst.l   d5
    bmi.s   .uf_cache_kept
    move.b  d5, MSTE_CACHE.w        ; a Mega STE's cache as it was
.uf_cache_kept:
    movem.l (sp)+, d0-d5/a0-a3
    rts

; -----------------------------------------------------------------------
; The firmware's built-in hardware tests (rp/src/include/selftest.h). The
; RP has put the programs in the window at SELFTEST_ADDR, laid out as
; target/atarist/blaster/tools/selftest_blob.py writes them.
;
; test_launch is TOS's shell, through res_exec: a process, in user mode,
; owning all free memory, with its basepage at 4(sp). It takes supervisor
; mode on a stack in its own memory, which nothing TOS does can reach,
; shrinks that memory to what it keeps, and runs the tests. Then it
; starts the real shell as its child, as TOS would have, and if that ever
; ends, ends too. In: a3 = the resident's block.
; -----------------------------------------------------------------------
test_launch:
    move.l  4(sp), a4               ; a4: our basepage
    clr.l   -(sp)
    move.w  #GEMDOS_Super, -(sp)
    trap    #1
    addq.l  #6, sp
    lea     TL_KEEP(a4), sp         ; a stack in what we keep
    move.l  (res_exec_os-resident_start)(a3), EXEC_OS.w
    move.l  #TL_KEEP, -(sp)
    move.l  a4, -(sp)
    clr.w   -(sp)
    move.w  #GEMDOS_Mshrink, -(sp)
    trap    #1
    lea     12(sp), sp

    ; SBEXIT, then SBTEST where there is DMA sound (the resident has a DMA
    ; buffer) or SBYM where there is not. A Mega STE runs SBTEST again at
    ; 16 MHz with its cache on, then has its setting back.
    moveq   #0, d0                  ; SBEXIT
    bsr     run_image
    moveq   #1, d0                  ; SBTEST, with DMA sound
    tst.l   (res_sb-resident_start+SB_BUF)(a3)
    bne.s   .tl_go
    moveq   #2, d0                  ; SBYM, without
.tl_go:
    bsr     run_image
    tst.b   (res_mste-resident_start)(a3)
    beq.s   .tl_shell
    move.b  MSTE_CACHE.w, -(sp)
    move.b  #3, MSTE_CACHE.w        ; 16 MHz, the cache on
    moveq   #1, d0                  ; SBTEST again
    bsr     run_image
    move.b  (sp)+, MSTE_CACHE.w

.tl_shell:
    bsr.s   pexec_new
    bmi.s   .tl_end
    move.l  EXEC_OS.w, 8(a6)        ; p_tbase: the shell
    bsr     pexec_go
.tl_end:
    move.w  #GEMDOS_Pterm0, -(sp)
    trap    #1

; A basepage over the largest free block (Pexec 5), with a copy of our
; environment and an empty command line. Out: a6 = it, N set when there
; is none. The traps keep d3-d7/a3-a6.
pexec_new:
    clr.l   -(sp)                   ; the environment: a copy of ours
    pea     rt_cmd(pc)              ; an empty command line
    clr.l   -(sp)                   ; no file
    move.w  #5, -(sp)
    move.w  #GEMDOS_Pexec, -(sp)
    trap    #1
    lea     16(sp), sp
    move.l  d0, a6
    tst.l   d0
    rts

; Load program d0 of the blob and run it, as TOS runs one from a disk: a
; basepage (pexec_new), its text and data copied in from the window, its
; BSS cleared and its fixups applied, then pexec_go.
run_image:
    lea     SELFTEST_ADDR, a4
    lsl.w   #2, d0
    move.l  (a4,d0.w), d1           ; the program's offset in the blob
    lea     (a4,d1.l), a5           ; a5: its header, $601A ...
    bsr.s   pexec_new
    bmi.s   .ri_done
    lea     256(a6), a0             ; the text, just after the basepage
    move.l  a0, d6                  ; d6: where it is, for the fixups
    move.l  a0, 8(a6)               ; p_tbase
    move.l  2(a5), d1               ; the text's length
    move.l  d1, 12(a6)
    move.l  a0, d2
    add.l   d1, d2
    move.l  d2, 16(a6)              ; p_dbase
    move.l  6(a5), d3               ; the data's length
    move.l  d3, 20(a6)
    add.l   d3, d2
    move.l  d2, 24(a6)              ; p_bbase
    move.l  10(a5), d4              ; the BSS's length
    move.l  d4, 28(a6)
    lea     28(a5), a1              ; the text and data, to copy
    move.l  d1, d5
    add.l   d3, d5
    bra.s   .ri_copy_in
.ri_copy:
    move.b  (a1)+, (a0)+
.ri_copy_in:
    subq.l  #1, d5
    bpl.s   .ri_copy
    bra.s   .ri_clr_in              ; a0 is at the BSS
.ri_clr:
    clr.b   (a0)+
.ri_clr_in:
    subq.l  #1, d4
    bpl.s   .ri_clr
    add.l   14(a5), a1              ; past the symbols: the fixups
    moveq   #0, d0                  ; the first, a long, a byte at a time
    moveq   #3, d7
.ri_first:
    lsl.l   #8, d0
    move.b  (a1)+, d0
    dbf     d7, .ri_first
    tst.l   d0
    beq.s   pexec_go                ; nothing to relocate
    move.l  d6, a0
    add.l   d0, a0
.ri_fix:
    add.l   d6, (a0)
.ri_next:
    moveq   #0, d0
    move.b  (a1)+, d0
    beq.s   pexec_go                ; 0: the end
    cmp.b   #1, d0
    bne.s   .ri_step
    lea     254(a0), a0             ; 1: on 254, nothing to fix there
    bra.s   .ri_next
.ri_step:
    add.l   d0, a0
    bra.s   .ri_fix
.ri_done:
    rts

; Run the basepage a6 (Pexec 4), then free its environment and itself,
; which mode 4 leaves to the caller.
pexec_go:
    clr.l   -(sp)
    move.l  a6, -(sp)               ; the basepage
    clr.l   -(sp)
    move.w  #4, -(sp)               ; just go
    move.w  #GEMDOS_Pexec, -(sp)
    trap    #1
    lea     16(sp), sp
    move.l  44(a6), -(sp)           ; p_env
    move.w  #GEMDOS_Mfree, -(sp)
    trap    #1
    addq.l  #6, sp
    move.l  a6, -(sp)
    move.w  #GEMDOS_Mfree, -(sp)
    trap    #1
    addq.l  #6, sp
    rts

rt_cmd:
    dc.b    0, 0                    ; a command line of no characters
    even

; -----------------------------------------------------------------------
; Tell the RP where the XPAD_REQ area in the RAM block is, and wait until
; the block's req pointer says so: the RP writes it from the command, and
; seeing it there is the only acknowledgement there is. On success the
; resident starts forwarding rumble (RQ_ON); on a timeout it never does,
; and req stays as the RP last had it.
;
; Waits a frame at a time on _frclock, resending every HS_RESEND frames in
; case one was lost, for at most HS_FRAMES frames. Each frame's wait is
; also capped (HS_SPIN), so a stopped VBL can slow the boot down but never
; hang it. In: a3 = RAM block. Clobbers d0-d4/a0-a1.
; -----------------------------------------------------------------------
req_handshake:
    move.l  a3, d4
    add.l   #(res_req-resident_start), d4   ; d4 = our XPAD_REQ's address
    lea     (res_ad_frame-resident_start+8)(a3), a1
    move.w  d4, (a1)                ; payload: low word first,
    swap    d4
    move.w  d4, 2(a1)               ; then the high word
    swap    d4
    moveq   #0, d3                  ; frames waited
.hs_send:
    lea     (res_ad_frame-resident_start)(a3), a1
    bsr     res_send                ; the ROM copy: it only reads, so fine
.hs_wait:
    move.l  FRCLOCK.w, d0
    move.w  #HS_SPIN, d1
.hs_vbl:
    cmp.l   FRCLOCK.w, d0
    dbne    d1, .hs_vbl             ; until the next VBL, or the cap
    cmp.l   XPAD_REQ_PTR_ADDR, d4
    beq.s   .hs_ok                  ; the RP has it
    addq.w  #1, d3
    cmp.w   #HS_FRAMES, d3
    bhs.s   .hs_done                ; give up: no rumble this session
    move.w  d3, d0
    and.w   #(HS_RESEND-1), d0
    beq.s   .hs_send
    bra.s   .hs_wait
.hs_ok:
    move.b  #1, (res_rq-resident_start+RQ_ON)(a3)
.hs_done:
    rts

; -----------------------------------------------------------------------
; Copy the RP's block into res_block, and its provider name into
; res_provider, then point both pointers into RAM. req is our request area
; if the handshake confirmed it and NULL otherwise, with XPAD_CAP_RUMBLE to
; match. From here do_xpad keeps the pads current. Runs after the
; handshake, so the copied caps already say what the RP knows. In: a3 =
; RAM block. Clobbers d0/a0-a2.
; -----------------------------------------------------------------------
mirror_block:
    lea     XPAD_BLOCK, a0
    lea     (res_block-resident_start)(a3), a1
    move.w  #(XB_SIZE/2-1), d0
.mb_copy:
    move.w  (a0)+, (a1)+            ; header and both buffers
    dbf     d0, .mb_copy
    lea     (res_block-resident_start)(a3), a1
    move.l  XB_PROVIDER(a1), a0     ; the name, in the window
    lea     (res_provider-resident_start)(a3), a2
    move.l  a2, XB_PROVIDER(a1)
    moveq   #(XB_NAME_LEN-1), d0
.mb_name:
    move.b  (a0)+, (a2)+
    dbf     d0, .mb_name
    clr.l   XB_REQ(a1)
    and.w   #($FFFF-XPAD_CAP_RUMBLE), XPAD_CAPS_OFF(a1)
    tst.b   (res_rq-resident_start+RQ_ON)(a3)
    beq.s   .mb_on
    lea     (res_req-resident_start)(a3), a2
    move.l  a2, XB_REQ(a1)
    or.w    #XPAD_CAP_RUMBLE, XPAD_CAPS_OFF(a1)
.mb_on:
    lea     (res_xm-resident_start)(a3), a2
    move.w  XPAD_SEQ_OFF(a1), XM_SEEN(a2)   ; the copy is current
    move.b  #1, XM_ON(a2)
    rts

; -----------------------------------------------------------------------
; Point the cookie d2 at d1: XPAD at the block (res_block, or the window
; when there is no RAM block), so any Xpad-aware program can find the
; controller without going near joyvec; SBLA at the OPL2's API.
;
; The jar is pairs of (id, value) ending in a (0, size) terminator, where
; size is the jar's total number of pairs, terminator included, as Atari
; defines it. Replace an existing entry, otherwise append if there is room.
; Runs from the installer, which is supervisor at boot, so the system
; variable at $5A0 is legal to touch here.
;
; TOS before 1.06 has no jar, which is most plain STs: then one is made
; in the RAM block a3 (JAR_PAIRS long), with a reset handler, because TOS
; that old does not clear _p_cookies at a warm reset and the jar would
; be left pointing into freed memory. Silently does nothing when there is
; no room, or no jar and no block (a3 = 0). In: d1 = value, d2 = id, a3 =
; the RAM block or 0. Clobbers d0/d3/a0-a1, saved by the installer.
; -----------------------------------------------------------------------
install_cookie:
    move.l  P_COOKIES.w, d0
    bne.s   .ic_jar
    move.l  a3, d0
    beq.s   .ic_done                ; no jar, and nowhere to make one
    lea     (res_jar-resident_start)(a3), a0
    clr.l   (a0)
    move.l  #JAR_PAIRS, 4(a0)
    move.l  RESVALID.w, (res_oldvalid-resident_start)(a3)
    move.l  RESVECTOR.w, (res_oldreset-resident_start)(a3)
    lea     (res_reset-resident_start)(a3), a1
    move.l  a1, RESVECTOR.w
    move.l  #RESMAGIC, RESVALID.w
    move.l  a0, P_COOKIES.w
    move.l  a0, d0
.ic_jar:
    move.l  d0, a0
    moveq   #0, d3                  ; pairs before the terminator

.ic_scan:
    move.l  (a0), d0
    beq.s   .ic_append              ; terminator reached
    cmp.l   d2, d0
    beq.s   .ic_replace
    addq.l  #8, a0                  ; next (id, value) pair
    addq.l  #1, d3
    bra.s   .ic_scan

.ic_replace:
    move.l  d1, 4(a0)
    rts

.ic_append:
    move.l  4(a0), d0               ; the jar's size, in pairs
    addq.l  #2, d3                  ; what it needs: these, ours, a terminator
    cmp.l   d0, d3
    bhi.s   .ic_done                ; jar full: the caller must enlarge it
    ; Lay the new terminator down before overwriting this pair, so a
    ; consumer scanning concurrently never runs off the end of the jar.
    clr.l   8(a0)
    move.l  d0, 12(a0)
    move.l  d1, 4(a0)
    move.l  d2, (a0)

.ic_done:
    rts

; -----------------------------------------------------------------------
; Find cookie d2 in the jar. Out: a0 at its value, and Z clear; Z set when
; there is no jar or no such cookie. Clobbers d0/a0.
; -----------------------------------------------------------------------
find_cookie:
    move.l  P_COOKIES.w, d0
    beq.s   .fc_done
    move.l  d0, a0
.fc_scan:
    move.l  (a0)+, d0
    beq.s   .fc_done
    cmp.l   d2, d0
    beq.s   .fc_got
    addq.l  #4, a0
    bra.s   .fc_scan
.fc_got:
    move.l  a0, d0                  ; not 0: Z clear
.fc_done:
    rts

; -----------------------------------------------------------------------
; Is there to be an OPL this session? Whenever the RP's core 1 is running
; (the window header's magic): through the DMA where there is DMA sound
; (_SND bit 1, which TOS sets on an STE, Mega STE, TT or Falcon), and
; through the YM on any ST. Out: d4 = what the write queue, and the DMA
; buffer if there is DMA, need, or 0. Clobbers d0/d2/a0.
; -----------------------------------------------------------------------
sb_wanted:
    moveq   #0, d4
    cmp.w   #SB_MAGIC, SB_HEADER+SB_HDR_MAGIC
    bne.s   .sw_done
    move.l  #SB_Q_SIZE, d4
    move.l  #SND_COOKIE, d2
    bsr.s   find_cookie
    beq.s   .sw_done
    btst    #SND_DMA8, 3(a0)        ; the value's low byte
    beq.s   .sw_done
    add.l   #SB_DMA_SIZE, d4
.sw_done:
    rts

; -----------------------------------------------------------------------
; Set the OPL up in the RAM block a3: after it, the DMA buffer if there is
; DMA (d4 says, from sb_wanted), then the write queue; sb_isr's store
; pointed at its sb_ptr in the block; the API's entry points as addresses
; in the block; and the SBLA cookie pointing at the API. Clobbers d0-d3/
; a0-a1.
; -----------------------------------------------------------------------
sb_install:
    lea     (res_sb-resident_start)(a3), a0
    lea     (sb_ptr-resident_start)(a3), a1
    move.l  a1, (sb_isr_store-resident_start)(a3)
    move.l  a3, d0
    add.l   #(resident_end-resident_start), d0
    clr.l   SB_BUF(a0)
    cmp.l   #SB_Q_SIZE, d4
    beq.s   .si_nodma
    move.l  d0, SB_BUF(a0)
    add.l   #SB_DMA_SIZE, d0
.si_nodma:
    move.l  d0, SB_QBUF(a0)
    lea     (res_api-resident_start)(a3), a1
    lea     (sb_write-resident_start)(a3), a0
    move.l  a0, API_WRITE(a1)
    lea     (sb_status-resident_start)(a3), a0
    move.l  a0, API_STATUS(a1)
    lea     (sb_open-resident_start)(a3), a0
    move.l  a0, API_OPEN(a1)
    lea     (sb_openas-resident_start)(a3), a0
    move.l  a0, API_OPENAS(a1)
    lea     (sb_close-resident_start)(a3), a0
    move.l  a0, API_CLOSE(a1)
    lea     (sb_delay-resident_start)(a3), a0
    move.l  a0, API_DELAY(a1)
    lea     (sb_out-resident_start)(a3), a0
    move.l  a0, API_OUT(a1)
    lea     (sb_in-resident_start)(a3), a0
    move.l  a0, API_IN(a1)
    lea     (res_levels-resident_start)(a3), a0
    move.l  a0, API_LEVELS(a1)
    move.l  a1, d1
    move.l  #SBLA_COOKIE, d2
    bra     install_cookie

; -----------------------------------------------------------------------
; Resident block — copied verbatim into RAM and run from there. Must be
; position independent: it references its own data/subroutines PC-relative and
; the shared region by absolute address. Two entry points share one injection
; routine: resident_start (offset 0) goes on the VBL autovector ($70);
; resident_etv_start goes on etv_timer ($400). Only one is hooked per session
; (the installer picks from HOOK_FLAG_ADDR). Both preserve every register they
; touch and tail-chain into the saved original handler.
; -----------------------------------------------------------------------
    even
; VBL autovector ($70) entry: fires every vsync. Inject, then chain.
resident_start:
    ; Save the FULL register set, not just our scratch: we jsr into the system
    ; joyvec/mousevec, and mousevec (line-A / AES cursor machinery) can clobber
    ; d3-d7/a3-a6. Restoring only d0-d2/a0-a2 would leak that corruption back into
    ; the interrupted program -> intermittent bombs.
    movem.l d0-d7/a0-a6, -(sp)
    bsr     res_tick
    bra     res_chain

    even
; etv_timer ($400) entry: TOS calls this at 50 Hz, from every fourth Timer C
; tick. Inject, then chain with TOS's IPL put back.
resident_etv_start:
    move.w  sr, -(sp)
    movem.l d0-d7/a0-a6, -(sp)
    ; A stream's Timer A must not wait for us, or it loses samples and the
    ; music plays slow: we are inside TOS's Timer C interrupt, at IPL 6,
    ; which every MFP interrupt needs below it. So while we work, and only
    ; then, the IPL is 5. Timer A outranks Timer C in the MFP, so its
    ; in-service bit does not hold Timer A back. TOS writes the YM at IPL
    ; 7, so the stream's interrupt cannot land inside one of its writes.
    lea     res_sb(pc), a0
    tst.b   SB_RUN(a0)
    beq.s   .etv_go
    cmp.w   #SBO_STREAM, SB_OUT(a0)
    bne.s   .etv_go
    move.w  #$2500, sr
.etv_go:
    bsr     res_tick
    movem.l (sp)+, d0-d7/a0-a6
    move.w  (sp)+, sr
    move.l  orig_hook(pc), -(sp)
    rts

; Shared chain tail: restore registers and jump to the saved original handler.
; `push orig; rts` is valid for the $70 autovector (orig rte's the interrupt
; frame) and the $400 subroutine (orig rts's back to TOS' MFP ISR, which rte's).
res_chain:
    movem.l (sp)+, d0-d7/a0-a6
    move.l  orig_hook(pc), -(sp)
    rts

    even
; res_tick — the tick's work, with a Mega STE's cache off (MSTE_CACHE):
; everything it reads from the cartridge must come from the cartridge,
; and every ROM3 word it sends must reach it. Free to clobber registers.
res_tick:
    move.b  res_mste(pc), d0
    beq     do_inject
    move.b  MSTE_CACHE.w, -(sp)
    bclr    #0, MSTE_CACHE.w
    bsr     do_inject
    move.b  (sp)+, MSTE_CACHE.w
    rts

    even
; do_inject — the joystick + (optional) mouse injection shared by both entries.
; The caller has already saved d0-d7/a0-a6, so this is free to clobber registers.
; Returns via rts.
do_inject:
    move.b  BT_JOY_BYTE, d0         ; current controller state (read OK)
    lea     res_prev(pc), a1
    cmp.b   (a1), d0
    beq.s   .di_mouse               ; unchanged -> skip joystick, try mouse
    move.b  d0, (a1)                ; remember new state

    ; Translate to an IKBD joystick byte: the direction bits (0-3) already match
    ; the IKBD encoding and pass through unchanged; move our fire (bit 6) to the
    ; IKBD fire position (bit 7).
    move.b  d0, d1
    and.b   #$0F, d1
    btst    #6, d0
    beq.s   .di_nofire
    bset    #7, d1
.di_nofire:
    ; Build a real IKBD joystick packet and call the CURRENT joyvec (read live
    ; from the KBDVECS slot). TOS delivers joystick packets as three bytes
    ; [$FF, joystick0, joystick1] with the $FF header at an ODD address, so a
    ; consumer that reads `move.w 1(a0)` (e.g. PP's JOYMOUT tester) gets joy0/joy1
    ; as an aligned word. We drive joystick 1, so our state goes in the joy1 byte
    ; and joy0 is left idle. res_pkt is even-aligned, so res_pkt+1 is the odd
    ; header byte we hand to the vector.
    lea     res_pkt(pc), a0
    move.b  #$FF, 1(a0)             ; header at odd address (res_pkt+1)
    clr.b   2(a0)                   ; joystick 0 = idle
    move.b  d1, 3(a0)              ; joystick 1 = our state
    move.l  res_joyslot(pc), a1     ; address of the KBDVECS joyvec slot
    move.l  (a1), d2                ; current joyvec (live read)
    beq.s   .di_mouse               ; no handler installed -> skip to mouse
    move.l  d2, a1
    addq.l  #1, a0                  ; a0 -> $FF header (odd address)
    ; Block the IKBD ACIA interrupt (IPL 6) across the call, same as the mousevec
    ; call below: driving joyvec leaves the ACIA unmasked, so a real IKBD packet
    ; could otherwise re-enter joyvec on top of us.
    move.w  sr, -(sp)
    ori.w   #$0700, sr
    jsr     (a1)                    ; joyvec convention: a0 -> [$FF, joy0, joy1]
    move.w  (sp)+, sr

.di_mouse:
    ; --- Mouse: while enabled, inject a relative IKBD mouse packet every frame
    ; the stick is deflected (relative deltas accumulate) or the button changed.
    ; Calls the live mousevec, so GEM's cursor (read via graf_mkstate) moves.
    tst.b   BT_MOUSE_ENABLED
    beq.s   .di_done                ; mouse mode off -> done
    move.b  BT_MOUSE_BTN, d0        ; IKBD buttons (bit1 = left = R3)
    move.b  BT_MOUSE_DX, d1         ; signed dx
    move.b  BT_MOUSE_DY, d2         ; signed dy
    tst.b   d1
    bne.s   .di_domouse             ; moving in x -> inject
    tst.b   d2
    bne.s   .di_domouse             ; moving in y -> inject
    lea     res_mprev(pc), a1       ; idle: inject only if the button changed
    cmp.b   (a1), d0
    beq.s   .di_done
.di_domouse:
    lea     res_mprev(pc), a1
    move.b  d0, (a1)                ; remember button state
    or.b    #$F8, d0               ; relative-mouse header: $F8 | buttons
    lea     res_mpkt(pc), a0
    move.b  d0, (a0)               ; header
    move.b  d1, 1(a0)             ; dx
    move.b  d2, 2(a0)             ; dy
    move.l  res_mouseslot(pc), a1   ; address of the KBDVECS mousevec slot
    move.l  (a1), d0                ; current mousevec (live read)
    beq.s   .di_done                ; no handler installed -> skip
    move.l  d0, a1
    ; Block the IKBD ACIA interrupt (IPL 6) across the call: driving mousevec
    ; leaves the ACIA unmasked, so a real IKBD packet could otherwise re-enter
    ; mousevec on top of us and corrupt its state.
    move.w  sr, -(sp)
    ori.w   #$0700, sr
    jsr     (a1)                    ; mousevec convention: a0 -> [header, dx, dy]
    move.w  (sp)+, sr
.di_done:
    bsr.s   do_xpad
    bsr     do_rumble
    bsr     do_sb
    rts

    even
; do_xpad — bring res_block up to date with the RP's block. The RP commits a
; new front buffer every 20 ms, seq then active; this copies that buffer into
; res_block's back buffer and commits it the same way, so a consumer reading
; the copy gets what xpad_read() expects of any provider. A consumer
; interrupted mid-read sees seq move and reads again. If the RP committed
; during the copy, the copy is left uncommitted and the next tick redoes it.
; Free to clobber registers: do_inject's callers saved them all.
do_xpad:
    lea     res_xm(pc), a2
    tst.b   XM_ON(a2)
    beq.s   .dx_done                ; Xpad off, or no copy made
    lea     XPAD_BLOCK, a0
    move.w  XPAD_SEQ_OFF(a0), d2    ; the RP's seq,
    cmp.w   XM_SEEN(a2), d2
    beq.s   .dx_done                ; nothing new since the last copy
    move.b  XPAD_ACTIVE_OFF(a0), d3 ; and the buffer it is showing
    lea     XB_PADS(a0), a1
    btst    #0, d3
    beq.s   .dx_from
    lea     XB_PADS_LEN(a1), a1
.dx_from:
    lea     res_block(pc), a3
    lea     XB_PADS(a3), a4         ; into whichever of ours is not showing
    btst    #0, XPAD_ACTIVE_OFF(a3)
    bne.s   .dx_to
    lea     XB_PADS_LEN(a4), a4
.dx_to:
    moveq   #(XB_PADS_LEN/4-1), d0
.dx_copy:
    move.l  (a1)+, (a4)+
    dbf     d0, .dx_copy
    cmp.w   XPAD_SEQ_OFF(a0), d2
    bne.s   .dx_done                ; the RP moved meanwhile: next tick
    cmp.b   XPAD_ACTIVE_OFF(a0), d3
    bne.s   .dx_done
    addq.w  #1, XPAD_SEQ_OFF(a3)    ; commit: seq first,
    eori.b  #1, XPAD_ACTIVE_OFF(a3) ; then show the buffer just written
    move.w  d2, XM_SEEN(a2)
.dx_done:
    rts

    even
; do_rumble — forward the request area to the RP. Sends the whole state, all
; four pads, never a change, because the RP holds one pending command and can
; drop a frame: the next one must be enough on its own. Sends when seq moves
; (at most every RQ_MIN_GAP, longer than the RP's 20 ms poll, so two
; different frames cannot land in one poll and lose the second), and every
; RQ_KEEPALIVE while any motor is on, plus once more after they all go off in
; case that stop was the frame that got lost. Nothing at all until a consumer
; first bumps seq, so the terminal and the desktop see no ROM3 traffic from
; here. Free to clobber registers: do_inject's callers saved them all.
do_rumble:
    lea     res_rq(pc), a2
    tst.b   RQ_ON(a2)
    beq.s   .dr_done                ; no request area confirmed: nothing to do
    move.l  HZ200.w, d4             ; now
    move.l  d4, d5
    sub.l   RQ_LAST(a2), d5         ; 5 ms ticks since the last frame
    lea     res_req(pc), a3
    move.b  2(a3), d3               ; req.seq, read before the levels
    cmp.b   RQ_SEEN(a2), d3
    beq.s   .dr_keepalive
    cmp.l   #RQ_MIN_GAP, d5
    bhs.s   .dr_send                ; changed, and far enough from the last
.dr_keepalive:
    cmp.l   #RQ_KEEPALIVE, d5
    blo.s   .dr_done                ; not due yet
    tst.b   RQ_NZ(a2)
    bne.s   .dr_send                ; a motor is on: keep it on
    tst.b   RQ_QUIET(a2)
    beq.s   .dr_done                ; all off, and the stop already repeated
.dr_send:
    move.b  d3, RQ_SEEN(a2)
    move.l  d4, RQ_LAST(a2)
    lea     4(a3), a0               ; req.rumble[0][0]
    lea     res_rq_frame+8(pc), a1  ; the frame's four payload words
    moveq   #0, d0
    move.l  (a0)+, d1               ; pads 0 and 1
    move.l  d1, (a1)+
    or.l    d1, d0
    move.l  (a0), d1                ; pads 2 and 3
    move.l  d1, (a1)
    or.l    d1, d0
    sne     d0                      ; d0.b = $FF if any motor is on
    move.b  RQ_NZ(a2), d1           ; what the last frame said
    move.b  d0, RQ_NZ(a2)
    not.b   d0
    and.b   d0, d1                  ; on before, all off now: owe one repeat
    move.b  d1, RQ_QUIET(a2)
    lea     res_rq_frame(pc), a1
    bsr     res_send
.dr_done:
    rts

    even
; do_sb — the OPL's half of the tick. While a program has the device
; open, start the DMA looping over the RAM buffer, then on every tick
; refill what it has played since the last one from the RP's ring, as
; much as the RP has rendered, copy the visualiser record for what is
; being heard, and send the RP the writes queued since the last tick
; with where we have read to and what is being heard. The RP renders
; ahead of that, so this is what paces it. Only the hook touches the DMA
; or sends to the RP: the API (below) only touches RAM, so it can be
; called from user mode, and frames never interleave.
; Free to clobber registers: do_inject's callers saved them all.
do_sb:
    lea     res_sb(pc), a2
    tst.l   SB_QBUF(a2)
    beq     .ds_done                ; no OPL this session
    move.b  SB_WANT(a2), d0
    cmp.b   SB_RUN(a2), d0
    beq     .ds_steady
    move.b  d0, SB_RUN(a2)
    sf      SB_OWNED(a2)            ; the next tick learns whose it is
    tst.b   d0
    bne.s   .ds_start
    ; Closed: stop, and the RP stops too once our frames stop.
    cmp.w   #SBO_DMA, SB_OUT(a2)
    bne.s   .ds_ymoff
    clr.b   DMA_CTRL.w
    rts
.ds_ymoff:
    cmp.w   #SBO_STREAM, SB_OUT(a2)
    bne.s   .ds_quiet
    bsr     sb_timera_off
.ds_quiet:
    bra     sb_ym_quiet

.ds_start:
    move.w  SB_HEADER+SB_HDR_WRITE, d0
    and.w   #(SB_RING_SIZE-16), d0  ; a whole frame of any output
    move.w  d0, SB_R(a2)            ; read from where the RP has got to
    move.w  d0, d1                  ; and heard: there, but for the DMA
    cmp.w   #SBO_YM, SB_OUT(a2)
    beq     .ds_ymstart
    cmp.w   #SBO_STREAM, SB_OUT(a2)
    beq     .ds_streamstart
    move.l  SB_BUF(a2), a0          ; silence to start with
    move.w  #(SB_DMA_SIZE/4-1), d1
.ds_clear:
    clr.l   (a0)+
    dbf     d1, .ds_clear
    clr.b   DMA_CTRL.w
    move.l  SB_BUF(a2), d0
    move.b  d0, DMA_START_L.w
    lsr.l   #8, d0
    move.b  d0, DMA_START_M.w
    lsr.l   #8, d0
    move.b  d0, DMA_START_H.w
    move.l  SB_BUF(a2), d0
    add.l   #SB_DMA_SIZE, d0
    move.b  d0, DMA_END_L.w
    lsr.l   #8, d0
    move.b  d0, DMA_END_M.w
    lsr.l   #8, d0
    move.b  d0, DMA_END_H.w
    move.b  #SB_DMA_MODE, DMA_MODE.w
    move.b  #3, DMA_CTRL.w          ; play, looping
    clr.w   SB_W(a2)
    move.w  SB_R(a2), d1
    sub.w   #SB_DMA_SIZE, d1        ; heard: a buffer of silence before it
    and.w   #(SB_RING_SIZE-1), d1
    bra     sb_send

.ds_steady:
    tst.b   d0
    beq     .ds_done                ; closed
    bsr     sb_owner
    cmp.w   #SBO_YM, SB_OUT(a2)
    beq     .ds_ym
    cmp.w   #SBO_STREAM, SB_OUT(a2)
    beq     .ds_stream
    ; Where the DMA is, read as STDL does: middle and high again, so a
    ; carry between the reads cannot give a position 256 bytes out.
.ds_cnt:
    move.b  DMA_CNT_H.w, d1
    move.b  DMA_CNT_M.w, d2
    move.b  DMA_CNT_L.w, d3
    cmp.b   DMA_CNT_M.w, d2
    bne.s   .ds_cnt
    cmp.b   DMA_CNT_H.w, d1
    bne.s   .ds_cnt
    lsl.w   #8, d2
    move.b  d3, d2                  ; low word of the play address
    sub.w   SB_BUF+2(a2), d2
    and.w   #(SB_DMA_SIZE-1), d2    ; the play offset in the buffer
    ; Room: what it has played since we last wrote, less a long's grace.
    move.w  d2, d4
    sub.w   SB_W(a2), d4
    subq.w  #4, d4
    and.w   #(SB_DMA_SIZE-4), d4
    ; Rendered and not yet read.
    move.w  SB_HEADER+SB_HDR_WRITE, d5
    sub.w   SB_R(a2), d5
    and.w   #(SB_RING_SIZE-4), d5
    cmp.w   d4, d5
    bhs.s   .ds_piece
    move.w  d5, d4                  ; d4 = bytes to copy, a multiple of 4
    ; In pieces that wrap neither the buffer nor the ring.
.ds_piece:
    tst.w   d4
    beq.s   .ds_heard
    move.w  #SB_DMA_SIZE, d5
    sub.w   SB_W(a2), d5
    move.w  #SB_RING_SIZE, d6
    sub.w   SB_R(a2), d6
    cmp.w   d5, d6
    bhs.s   .ds_k1
    move.w  d6, d5
.ds_k1:
    cmp.w   d4, d5
    bls.s   .ds_k2
    move.w  d4, d5                  ; this piece
.ds_k2:
    move.l  SB_BUF(a2), a1
    add.w   SB_W(a2), a1
    lea     SB_RING, a0
    add.w   SB_R(a2), a0
    move.w  d5, d6
    lsr.w   #2, d6
    subq.w  #1, d6
.ds_copy:
    move.l  (a0)+, (a1)+
    dbf     d6, .ds_copy
    add.w   d5, SB_W(a2)
    and.w   #(SB_DMA_SIZE-1), SB_W(a2)
    add.w   d5, SB_R(a2)
    and.w   #(SB_RING_SIZE-1), SB_R(a2)
    sub.w   d5, d4
    bra.s   .ds_piece

.ds_heard:
    ; What is being heard: where we have read to, less what is in the
    ; buffer and not yet played.
    move.w  SB_W(a2), d0
    sub.w   d2, d0
    and.w   #(SB_DMA_SIZE-1), d0
    move.w  SB_R(a2), d1
    sub.w   d0, d1
    and.w   #(SB_RING_SIZE-1), d1   ; d1 = the ring offset being heard
.ds_levels:
    ; Its block's visualiser record, into RAM, for adlibLevels' readers:
    ; the record, then seq, so a reader that sees seq move reads again.
    ; In: d1 = the ring offset being heard.
    move.w  d1, d0
    move.b  SB_LSH(a2), d3
    lsr.w   d3, d0                  ; its block, times 32: the record
    and.w   #$1E0, d0               ; 16 records of 32
    lea     SB_LEVELS, a0
    add.w   d0, a0
    lea     res_levels(pc), a1
    movem.l (a0), d3-d7/a3-a5
    movem.l d3-d7/a3-a5, 2(a1)
    addq.w  #1, (a1)
    bra     sb_send
.ds_done:
    rts

    ; ---- YM notes: the register set for _hz_200's now -----------------
.ds_ymstart:
    move.w  d0, SB_R0(a2)
    move.l  HZ200.w, SB_HZ0(a2)
    bra     sb_send
.ds_ym:
    move.l  HZ200.w, d0             ; 5 ms ticks since the start: frames,
    sub.l   SB_HZ0(a2), d0          ; so the music keeps time whatever the
    lsl.w   #4, d0                  ; hook's rate
    add.w   SB_R0(a2), d0
    and.w   #(SB_RING_SIZE-SB_YM_BYTES), d0
    move.w  d0, SB_R(a2)
    lea     SB_RING, a0
    add.w   d0, a0
    lea     YM_SELECT.w, a1
    move.w  sr, -(sp)
    ori.w   #$0700, sr              ; TOS's floppy code shares the YM
    moveq   #0, d1
.ym_reg:
    move.b  d1, (a1)
    cmp.b   #7, d1
    bne.s   .ym_plain
    move.b  (a1), d2                ; the mixer: TOS's port bits stay
    and.b   #$C0, d2
    or.b    7(a0), d2
    move.b  d2, 2(a1)
    bra.s   .ym_next
.ym_plain:
    move.b  (a0,d1.w), 2(a1)
.ym_next:
    addq.w  #1, d1
    cmp.w   #11, d1
    bne.s   .ym_reg
    move.w  (sp)+, sr
    move.w  SB_R(a2), d1            ; heard: the set just written
    bra     .ds_levels

    ; ---- a stream: Timer A plays the ring a sample at a time ----------
.ds_streamstart:
    move.l  #SB_RING, d1
    add.w   d0, d1
    lea     sb_ptr(pc), a1
    move.l  d1, (a1)                ; where the interrupt reads from
    bsr     sb_ym_dac
    bsr     sb_timera_on
    move.w  SB_R(a2), d1
    bra     sb_send
.ds_stream:
    move.l  sb_ptr(pc), d1          ; where the interrupt has read to
    sub.l   #SB_RING, d1
    and.w   #(SB_RING_SIZE-SB_STREAM_BYTES), d1
    move.w  d1, SB_R(a2)            ; and heard: nothing between it and us
    bra     .ds_levels

    even
; sb_ym_dac — the YM as a three-channel DAC for a stream: tones and noise
; off on A-C (the port bits kept), periods and volumes 0. sb_ym_quiet —
; the volumes 0, which is how a session leaves it. Both at IPL 7, as TOS
; shares the YM's port A with the floppy. Clobbers d0-d1/a0.
sb_ym_dac:
    lea     YM_SELECT.w, a0
    move.w  sr, -(sp)
    ori.w   #$0700, sr
    move.b  #7, (a0)
    move.b  (a0), d0
    or.b    #$3F, d0
    move.b  d0, 2(a0)
    moveq   #5, d1
.yd_period:
    move.b  d1, (a0)
    clr.b   2(a0)
    dbf     d1, .yd_period
    move.w  (sp)+, sr
sb_ym_quiet:
    lea     YM_SELECT.w, a0
    move.w  sr, -(sp)
    ori.w   #$0700, sr
    moveq   #10, d1
.yq_vol:
    move.b  d1, (a0)
    clr.b   2(a0)
    subq.w  #1, d1
    cmp.w   #8, d1
    bge.s   .yq_vol
    move.w  (sp)+, sr
    rts

; sb_timera_on / _off — Timer A for a stream, in delay mode at /4, as
; md-doom clocks its YM samples: Timer A, not Timer D, which clocks the
; serial port, so a stream leaves the modem port and COMpad working; and
; the MFP's first in priority. Its vector (kept in sb_isr's XBRA header),
; control register, enable and mask bits are put back on the way out, and
; its data register as it read, which is the reload value only while the
; timer is stopped. In: a2 = res_sb. Clobbers d0/a0.
sb_timera_on:
    move.w  sr, -(sp)
    ori.w   #$0700, sr
    lea     sb_isr(pc), a0
    move.l  VEC_TIMERA.w, -4(a0)
    move.b  MFP_TACR.w, d0
    and.b   #$0F, d0
    move.b  d0, SB_OLDTAC(a2)
    move.b  MFP_TADR.w, SB_OLDTAD(a2)
    move.b  MFP_IERA.w, d0
    and.b   #$20, d0
    move.b  d0, SB_OLDIE(a2)
    move.b  MFP_IMRA.w, d0
    and.b   #$20, d0
    move.b  d0, SB_OLDIM(a2)
    clr.b   MFP_TACR.w              ; Timer A stopped
    move.l  a0, VEC_TIMERA.w
    move.b  SB_TADR(a2), MFP_TADR.w
    move.b  #1, MFP_TACR.w          ; and started, delay mode at /4
    bset    #5, MFP_IERA.w
    bset    #5, MFP_IMRA.w
    move.w  (sp)+, sr
    rts

sb_timera_off:
    move.w  sr, -(sp)
    ori.w   #$0700, sr
    bclr    #5, MFP_IERA.w
    bclr    #5, MFP_IMRA.w
    clr.b   MFP_TACR.w
    move.b  #$DF, MFP_IPRA.w        ; nothing left pending
    lea     sb_isr(pc), a0
    move.l  -4(a0), VEC_TIMERA.w
    move.b  SB_OLDTAD(a2), MFP_TADR.w
    move.b  SB_OLDTAC(a2), MFP_TACR.w
    move.b  SB_OLDIE(a2), d0
    or.b    d0, MFP_IERA.w
    move.b  SB_OLDIM(a2), d0
    or.b    d0, MFP_IMRA.w
    move.w  (sp)+, sr
    rts

; sb_isr — Timer A, a stream's sample: the ring frame's three longs, $08
; 0 a 0, $09 0 b 0 and $0A 0 c 0, each a register select at $FF8800 and
; its volume at $FF8802 in one MOVE.L, as BLASTER's replay writes them,
; read from the ring in the cartridge window itself. It keeps one
; register: the read pointer is read PC-relative and stored through an
; address sb_install writes in (sb_isr_store), since the code runs from
; wherever Malloc put it. It checks for the ring's end itself: a frame
; cannot say where the next is, because the ring holds the last
; session's bytes until the RP has rendered this one's.
    even
    dc.b    "XBRA", "SBLA"
    dc.l    0                       ; Timer A's vector before
sb_isr:
    move.l  a0, -(sp)
    move.l  sb_ptr(pc), a0
    move.l  (a0)+, YM_SELECT.w
    move.l  (a0)+, YM_SELECT.w
    move.l  (a0)+, YM_SELECT.w
    addq.l  #4, a0
    cmp.l   #(SB_RING+SB_RING_SIZE), a0
    bne.s   .is_more
    lea     -SB_RING_SIZE(a0), a0
.is_more:
    dc.w    $23C8                   ; move.l a0,(sb_ptr).l, the address
sb_isr_store:                       ; sb_install writes here
    dc.l    0
    move.l  (sp)+, a0
    move.b  #$DF, MFP_ISRA.w        ; TOS's MFP ends its own service
    rte
sb_ptr:
    dc.l    0                       ; the next ring frame to play

; res_reset — the warm reset after we made the jar (install_cookie): the
; jar goes with the RAM, so _p_cookies is emptied, resvalid and resvector
; put back as they were, and the reset passed on, or returned through
; a6, as TOS calls it.
    even
    dc.b    "XBRA", "SBLA"
res_oldreset:
    dc.l    0
res_reset:
    clr.l   P_COOKIES.w
    move.l  res_oldvalid(pc), RESVALID.w
    move.l  res_oldreset(pc), RESVECTOR.w
    cmp.l   #RESMAGIC, RESVALID.w
    bne.s   .rr_ret
    move.l  RESVECTOR.w, a0
    jmp     (a0)
.rr_ret:
    jmp     (a6)
res_oldvalid:
    dc.l    0

    even
; sb_send — the tick's frame to the RP over ROM3, as res_send frames it:
; header, command, size, the zero token, where we have read to (SB_R),
; what is being heard (d1), the program's stream time now and at the
; first event (the RP's samples, low words: sound.h), the output and its
; rate (SB_OUT, SB_HZ), then the events queued since the last
; frame, as many as SB_FRAME_MAX allows without parting a delay from its
; count. The stream time of each event is followed as it goes, so the
; next frame can say where it starts. In: a2 = res_sb, d1 = heard.
; Clobbers d0-d6/a0-a1.
sb_send:
    move.w  SB_QW(a2), d3
    sub.w   SB_QR(a2), d3
    and.w   #(SB_Q_SIZE-1), d3
    lsr.w   #1, d3                  ; words queued
    cmp.w   #SB_FRAME_MAX, d3
    bls.s   .sn_go
    move.l  SB_QBUF(a2), a1         ; too many: stop short, between events
    move.w  SB_QR(a2), d4
    moveq   #0, d3
.sn_cut:
    cmp.w   #(SB_FRAME_MAX-1), d3
    bhs.s   .sn_go
    move.w  (a1,d4.w), d0
    addq.w  #1, d3
    addq.w  #2, d4
    and.w   #(SB_Q_SIZE-1), d4
    cmp.w   #SBE_DELAY, d0
    bne.s   .sn_cut
    addq.w  #1, d3                  ; a delay's count goes with it
    addq.w  #2, d4
    and.w   #(SB_Q_SIZE-1), d4
    bra.s   .sn_cut
.sn_go:
    move.l  #ROM3_CMD_ADDR, a0
    move.w  #CMD_HEADER, d0
    tst.b   (a0,d0.w)               ; header, not in the checksum
    move.w  #APP_SB_STREAM, d0
    move.w  d0, d2
    tst.b   (a0,d0.w)
    move.w  d3, d0
    add.w   d0, d0
    add.w   #16, d0                 ; size: token, six words, the events
    add.w   d0, d2
    tst.b   (a0,d0.w)
    moveq   #0, d0
    tst.b   (a0,d0.w)               ; the token, two zero words
    tst.b   (a0,d0.w)
    move.w  SB_R(a2), d0
    add.w   d0, d2
    tst.b   (a0,d0.w)
    move.w  d1, d0
    add.w   d0, d2
    tst.b   (a0,d0.w)
    move.w  SB_T+2(a2), d0          ; now
    add.w   d0, d2
    tst.b   (a0,d0.w)
    move.w  SB_TC(a2), d0           ; the first event's
    add.w   d0, d2
    tst.b   (a0,d0.w)
    move.w  SB_OUT(a2), d0          ; the output,
    add.w   d0, d2
    tst.b   (a0,d0.w)
    move.w  SB_HZ(a2), d0           ; and its rate
    add.w   d0, d2
    tst.b   (a0,d0.w)
    move.l  SB_QBUF(a2), a1
    move.w  SB_QR(a2), d4
    move.w  SB_TC(a2), d5
    moveq   #0, d6                  ; set: the next word is a delay's count
    subq.w  #1, d3
    bmi.s   .sn_sum
.sn_ev:
    move.w  (a1,d4.w), d0
    add.w   d0, d2
    tst.b   (a0,d0.w)
    tst.b   d6
    beq.s   .sn_word
    add.w   d0, d5
    moveq   #0, d6
    bra.s   .sn_next
.sn_word:
    cmp.w   #SBE_DELAY, d0
    bne.s   .sn_next
    moveq   #1, d6
.sn_next:
    addq.w  #2, d4
    and.w   #(SB_Q_SIZE-1), d4
    dbf     d3, .sn_ev
.sn_sum:
    tst.b   (a0,d2.w)               ; checksum
    move.w  d4, SB_QR(a2)
    move.w  d5, SB_TC(a2)
    rts

    even
; sb_owner — close the device for a program that has gone without
; closing it, so its DMA and music stop. The first tick after it opens
; notes the parent of the process that is running, which is the one
; that opened it; once that parent is running again, the program has
; ended. A program that stays resident (Ptermres) to play from its
; interrupts would be closed too: it must not open it before it does.
; The OS header's p_run is TOS 1.02's on; the DMA this needs is 1.06's.
; In: a2 = res_sb. Clobbers d0/a0.
sb_owner:
    move.l  SYSBASE.w, a0
    move.l  OSH_P_RUN(a0), a0
    move.l  (a0), d0                ; the process running now
    beq.s   .so_done
    tst.b   SB_OWNED(a2)
    bne.s   .so_check
    move.l  d0, a0
    move.l  BP_PARENT(a0), SB_PARENT(a2)
    st      SB_OWNED(a2)
    rts
.so_check:
    cmp.l   SB_PARENT(a2), d0
    bne.s   .so_done
    sf      SB_WANT(a2)             ; gone: the next tick stops it
.so_done:
    rts

    even
; The OPL's API, which the SBLA cookie's struct points at (fixed up to
; addresses in the RAM block by sb_install). C's calling convention:
; arguments on the stack, as longs, result in d0, d0-d1/a0-a1 free.
; They only touch RAM, so a program can call them from user mode; the
; hook does the rest.

; adlibOpen: adlibOpenAs(BLASTER_OUT_AUTO, 0), and 0 for a session.
sb_open:
    clr.l   -(sp)
    clr.l   -(sp)
    bsr.s   sb_openas
    addq.l  #8, sp
    tst.l   d0
    bmi.s   .op_done
    moveq   #0, d0
.op_done:
    rts

; adlibOpenAs(out, hz): a session through the output asked for. AUTO is
; the DMA where there is DMA, and otherwise the notes; DMA where there is
; none is refused (-2), as is a second session (-1). A stream's rate is
; Timer A's nearest to hz (0: 8 kHz), 2,410-19,820 Hz. Returns the
; rate: the stream's, the DMA's 25,033, or the notes' 200 a second. A
; session starts with the chip reset and the first write's bank stated,
; whatever was left in the queue before.
sb_openas:
    lea     res_sb(pc), a0
    tst.b   SB_WANT(a0)
    bne     .oa_busy
    move.l  4(sp), d0
    move.l  8(sp), d1
    tst.w   d0
    bne.s   .oa_out
    moveq   #SBO_DMA, d0            ; AUTO
    tst.l   SB_BUF(a0)
    bne.s   .oa_out
    moveq   #SBO_YM, d0
.oa_out:
    cmp.w   #SBO_DMA, d0
    bne.s   .oa_ym
    tst.l   SB_BUF(a0)
    beq     .oa_none
    move.w  #SB_DMA_HZ, d1
    move.b  #5, SB_LSH(a0)          ; a record a 1K of ring
    bra     .oa_go
.oa_ym:
    cmp.w   #SBO_YM, d0
    bne.s   .oa_stream
    move.w  #SB_YM_HZ, d1
    move.b  #1, SB_LSH(a0)          ; a record a 64 bytes (4 sets)
    bra.s   .oa_go
.oa_stream:
    cmp.w   #SBO_STREAM, d0
    bne     .oa_none
    tst.l   d1
    bne.s   .oa_hz
    move.w  #SB_STREAM_DEF, d1
.oa_hz:
    cmp.l   #SB_STREAM_MIN, d1
    bge.s   .oa_hz1
    move.l  #SB_STREAM_MIN, d1
.oa_hz1:
    cmp.l   #SB_STREAM_MAX, d1
    ble.s   .oa_hz2
    move.l  #SB_STREAM_MAX, d1
.oa_hz2:
    move.l  d2, -(sp)               ; Timer A's data: the nearest at /4,
    move.l  d1, d2
    lsr.l   #1, d2
    add.l   #TA_CLOCK, d2
    divu.w  d1, d2
    move.b  d2, SB_TADR(a0)
    and.l   #$FF, d2                ; and the rate that gives
    move.l  #TA_CLOCK, d1
    divu.w  d2, d1
    and.l   #$FFFF, d1
    move.l  (sp)+, d2
    moveq   #5, d0                  ; a record a 64, 128 or 256 samples,
    cmp.w   #6400, d1               ; so 10-26 ms, inside the RP's lead
    bcs.s   .oa_lsh
    addq.b  #1, d0
    cmp.w   #12800, d1
    bcs.s   .oa_lsh
    addq.b  #1, d0
.oa_lsh:
    move.b  d0, SB_LSH(a0)
    moveq   #SBO_STREAM, d0
.oa_go:
    move.w  d0, SB_OUT(a0)
    move.w  d1, SB_HZ(a0)
    st      SB_BANK(a0)             ; no bank yet: the next write says
    move.w  #SBE_RESET, d0
    bsr     sb_push
    st      SB_WANT(a0)
    moveq   #0, d0
    move.w  SB_HZ(a0), d0
    rts
.oa_busy:
    moveq   #-1, d0
    rts
.oa_none:
    moveq   #-2, d0
    rts

sb_close:
    lea     res_sb(pc), a0
    sf      SB_WANT(a0)
    rts

; adlibWrite(reg, val): reg is $000-$1FF, $100 and up being the OPL3's
; second bank.
sb_write:
    move.l  4(sp), d0
    move.l  8(sp), d1
; sb_reg: d0 = register, d1 = value. The timer registers stay here and
; drive the status; the rest go into the queue, while the device is
; open, behind a bank marker when the bank changes.
sb_reg:
    lea     res_sb(pc), a0
    and.w   #$1FF, d0
    cmp.w   #4, d0
    bhi.s   .sr_queue
    bne.s   .sr_low
    ; Timer control: an IRQ reset clears both flags; otherwise a masked
    ; timer's flag clears and a started, unmasked one's is set at once,
    ; which is all the AdLib detection code in games looks for.
    btst    #7, d1
    bne.s   .sr_irq
    move.b  SB_STAT(a0), d0
    btst    #6, d1
    beq.s   .sr_t1
    and.b   #$BF, d0
    bra.s   .sr_t2m
.sr_t1:
    btst    #0, d1
    beq.s   .sr_t2m
    or.b    #$40, d0
.sr_t2m:
    btst    #5, d1
    beq.s   .sr_t2
    and.b   #$DF, d0
    bra.s   .sr_tset
.sr_t2:
    btst    #1, d1
    beq.s   .sr_tset
    or.b    #$20, d0
.sr_tset:
    move.b  d0, SB_STAT(a0)
    rts
.sr_irq:
    clr.b   SB_STAT(a0)
    rts
.sr_low:
    cmp.w   #1, d0                  ; $01, waveform select, goes; the
    bne.s   .sr_done                ; timers' counts and $00 do not
.sr_queue:
    tst.b   d0
    beq.s   .sr_done                ; $100: nothing there either
    tst.b   SB_WANT(a0)
    beq.s   .sr_done                ; not open: nowhere to play it
    movem.l d2-d3, -(sp)
    move.w  d0, d2
    move.b  d1, d3
    lsr.w   #8, d0                  ; its bank, 0 or 1
    cmp.b   SB_BANK(a0), d0
    beq.s   .sr_same
    move.b  d0, SB_BANK(a0)
    addq.w  #SBE_BANK0, d0
    bsr     sb_push
.sr_same:
    move.w  d2, d0
    lsl.w   #8, d0                  ; the register, its bank shifted out
    move.b  d3, d0
    bsr     sb_push
    movem.l (sp)+, d2-d3
.sr_done:
    rts

; adlibDelay(us): time passes in the program's music. Kept in frames
; (16.16, so nothing is lost to rounding) and queued as a delay.
sb_delay:
    move.l  4(sp), d0
    lea     res_sb(pc), a0
    tst.b   SB_WANT(a0)
    beq.s   .dl_done
    movem.l d2-d3, -(sp)
.dl_chunk:
    move.l  d0, d2                  ; at most 65535 us at a time
    cmp.l   #$FFFF, d2
    bls.s   .dl_last
    move.l  #$FFFF, d2
.dl_last:
    sub.l   d2, d0
    mulu.w  #SB_US_FRAMES, d2
    moveq   #0, d3
    move.w  SB_FRAC(a0), d3
    add.l   d3, d2
    move.w  d2, SB_FRAC(a0)         ; what is less than a frame, for later
    swap    d2                      ; whole samples: at most 1642
    tst.w   d2
    beq.s   .dl_more
    move.l  d0, -(sp)
    move.w  #SBE_DELAY, d0
    move.w  d2, d1
    bsr     sb_push2
    move.l  (sp)+, d0
    and.l   #$FFFF, d2
    add.l   d2, SB_T(a0)            ; once queued: the hook reads it
.dl_more:
    tst.l   d0
    bne.s   .dl_chunk
    movem.l (sp)+, d2-d3
.dl_done:
    rts

; adlibStatus: the status register, as the timers have left it. The low
; bits read 0, which is how a program tells an OPL3 from an OPL2.
sb_status:
    lea     res_sb(pc), a0
    moveq   #0, d0
    move.b  SB_STAT(a0), d0
    beq.s   .st_done
    or.b    #$80, d0                ; IRQ: a timer has fired
.st_done:
    rts

; adlibOut(port, val): an AdLib's or an OPL3's ports, for code written for
; them. Even ports set the register ($388 bank 0, $38A bank 1), odd ones
; write it. Only the port's low two bits count.
sb_out:
    move.l  4(sp), d0
    move.l  8(sp), d1
    lea     res_sb(pc), a0
    btst    #0, d0
    bne.s   .ou_data
    and.w   #$FF, d1
    btst    #1, d0
    beq.s   .ou_bank0
    or.w    #$100, d1
.ou_bank0:
    move.w  d1, SB_LATCH(a0)
    rts
.ou_data:
    move.w  SB_LATCH(a0), d0
    bra     sb_reg

; adlibIn(port): the status from an even port, $FF from an odd one.
sb_in:
    btst    #0, 7(sp)
    beq.s   sb_status
    move.l  #$FF, d0
    rts

; sb_push: queue the word d0. sb_push2: d0 then d1, both or neither, so
; the hook never sees a delay without its count. Dropped when the queue
; is full: only a stalled hook lets it fill. In: a0 = res_sb. Clobbers
; a1.
sb_push:
    move.l  d2, -(sp)
    move.w  SB_QW(a0), d2
sb_push_at:
    move.l  SB_QBUF(a0), a1
    move.w  d0, (a1,d2.w)           ; the one free slot: never being read
    addq.w  #2, d2
    and.w   #(SB_Q_SIZE-1), d2
    cmp.w   SB_QR(a0), d2
    beq.s   sb_push_full
    move.w  d2, SB_QW(a0)           ; now the hook can see it
sb_push_full:
    move.l  (sp)+, d2
    rts

; Both words or neither: the queue's offset moves once, after the second.
sb_push2:
    move.l  d2, -(sp)
    move.w  SB_QW(a0), d2
    move.l  SB_QBUF(a0), a1
    move.w  d0, (a1,d2.w)
    addq.w  #2, d2
    and.w   #(SB_Q_SIZE-1), d2
    cmp.w   SB_QR(a0), d2
    beq.s   sb_push_full
    move.w  d1, d0
    bra.s   sb_push_at

    even
; res_send — one command to the RP over ROM3: header, command, size, the
; payload words, then the checksum (command + size + every payload word).
; Each word is the low 16 bits of a read's address, which the RP's PIO
; captures; the read itself returns nothing of interest. Nothing is waited
; for. Position independent, and only reads memory, so the installer can
; call the copy in ROM. In: a1 -> command.w, size.w, then size/2 words.
; Clobbers d0-d2/a0-a1.
res_send:
    move.l  #ROM3_CMD_ADDR, a0
    move.w  #CMD_HEADER, d0
    tst.b   (a0,d0.w)               ; header, not in the checksum
    move.w  (a1)+, d0               ; command
    move.w  d0, d2
    tst.b   (a0,d0.w)
    move.w  (a1)+, d0               ; payload size in bytes, token included
    add.w   d0, d2
    tst.b   (a0,d0.w)
    move.w  d0, d1
    lsr.w   #1, d1
    subq.w  #1, d1                  ; words - 1, for dbf
.rs_word:
    move.w  (a1)+, d0
    add.w   d0, d2
    tst.b   (a0,d0.w)
    dbf     d1, .rs_word
    tst.b   (a0,d2.w)               ; checksum
    rts

    even
res_prev:
    dc.b    0
    even
res_mste:
    dc.b    0                       ; non-zero on a Mega STE (res_tick)
    even
; exec_os while the hardware tests are to run (.uf_exit): on to
; test_launch, in the cartridge, which doesn't move. userfw.ld links the
; image from 0, so its labels are offsets into the cartridge.
res_exec:
    lea     resident_start(pc), a3
    jmp     ROM4_BASE+test_launch
res_exec_os:
    dc.l    0                       ; TOS's exec_os: the shell
res_pkt:
    dc.b    0,0,0,0
    even
res_joyslot:
    dc.l    0
    even
res_mprev:
    dc.b    0
    even
res_mpkt:
    dc.b    0,0,0
    even
res_mouseslot:
    dc.l    0
    even
; The Xpad request area consumers write, found through the block's req
; pointer once the RP has it. 16 bytes, laid out as xpad.h's XPAD_REQ, which
; holds no pointers so is the same on every machine (asserted in xpadstate.c).
res_req:
    dc.w    16                      ; size: xpad_req() refuses anything smaller
    dc.b    0, 0                    ; seq, reserved
    dc.b    0,0, 0,0, 0,0, 0,0      ; rumble[4][2]: low, high frequency motor
    dc.b    0,0,0,0                 ; led[4]: not honoured, no XPAD_CAP_LED
    even
res_rq_frame:
    dc.w    APP_XPAD_RUMBLE, 12, 0, 0   ; command, size, token (unused)
    dc.w    0, 0, 0, 0                  ; pads 0-3, filled in by do_rumble
    even
res_ad_frame:
    dc.w    APP_XPAD_REQ_ADDR, 8, 0, 0  ; command, size, token (unused)
    dc.w    0, 0                        ; address, filled in by req_handshake
    even
; do_rumble's state, at these offsets from res_rq.
RQ_ON               equ 0           ; byte: the RP has our request area
RQ_SEEN             equ 1           ; byte: req.seq at the last frame
RQ_NZ               equ 2           ; byte: the last frame had a motor on ($FF)
RQ_QUIET            equ 3           ; byte: an all-off frame owes a repeat
RQ_LAST             equ 4           ; long: _hz_200 at the last frame
res_rq:
    dc.b    0, 0, 0, 0
    dc.l    0
    even
; The Xpad block consumers read, filled in by mirror_block and kept current
; by do_xpad: laid out as xpad.h's XPAD on the m68k, the header and both
; buffers of four pads. Its provider pointer is res_provider, and its req
; pointer res_req.
res_block:
    dcb.b   XB_SIZE, 0
    even
res_provider:
    dcb.b   XB_NAME_LEN, 0
    even
; do_xpad's state, at these offsets from res_xm.
XM_ON               equ 0           ; byte: res_block is in use
XM_SEEN             equ 2           ; word: the RP's seq at the last copy
res_xm:
    dc.b    0, 0
    dc.w    0
    even
; The SBLA cookie's struct, struct blaster_api in
; target/atarist/blaster/src/blaster.h at version 4: the same cookie as
; the DMA emulator's, which on a plain ST is the one that answers. The
; entry points are filled in by sb_install.
API_WRITE           equ 12
API_STATUS          equ 16
API_OPEN            equ 28
API_CLOSE           equ 32
API_DELAY           equ 36
API_OUT             equ 40
API_IN              equ 44
API_LEVELS          equ 48
API_OPENAS          equ 52
res_api:
    dc.l    SBLA_COOKIE             ; magic
    dc.w    4                       ; version
    dc.w    1                       ; backend: the Multi-device
    dc.l    14                      ; flags: OPL2, OPL3, the YM
    dc.l    0, 0                    ; adlibWrite, adlibStatus
    dc.l    0, 0                    ; stats, log: the emulator's, not ours
    dc.l    0, 0, 0                 ; open, close, delay
    dc.l    0, 0                    ; out, in
    dc.l    0                       ; levels
    dc.l    0                       ; openAs
    even
; The SBLA struct's levels: seq, then the window's record for what is
; being heard (sblevel_record in rp/src/include/sbstream.h), copied by
; do_sb every tick while the device is open.
res_levels:
    dc.w    0
    dcb.b   32, 0
    even
; do_sb's and the API's state, at these offsets from res_sb.
SB_BUF              equ 0           ; long: the DMA buffer, 0 = no DMA
SB_W                equ 4           ; word: buffer offset written up to
SB_R                equ 6           ; word: ring offset read up to
SB_WANT             equ 8           ; byte: a program has it open
SB_RUN              equ 9           ; byte: the DMA is playing it
SB_QBUF             equ 10          ; long: the write queue
SB_QW               equ 14          ; word: queue offset the API writes at
SB_QR               equ 16          ; word: queue offset the hook reads at
SB_BANK             equ 18          ; byte: the bank the queue is in, $FF none
SB_STAT             equ 19          ; byte: the status's timer flags
SB_T                equ 20          ; long: the program's stream time, frames
SB_FRAC             equ 24          ; word: and what is less than a frame
SB_TC               equ 26          ; word: stream time at the queue's head
SB_LATCH            equ 28          ; word: adlibOut's register
SB_PARENT           equ 30          ; long: the opener's parent process
SB_OWNED            equ 34          ; byte: SB_PARENT is known
SB_OUT              equ 36          ; word: the session's output, SBO_*
SB_HZ               equ 38          ; word: its rate, as the RP is told it
SB_TADR             equ 42          ; byte: a stream's Timer A data
SB_LSH              equ 43          ; byte: ring offset >> this = record*32
SB_HZ0              equ 44          ; long: notes: _hz_200 at the start
SB_R0               equ 48          ; word: notes: the ring offset then
SB_OLDTAC           equ 50          ; byte: a stream: Timer A's control before,
SB_OLDTAD           equ 51          ; byte: its data,
SB_OLDIE            equ 52          ; byte: its IERA bit,
SB_OLDIM            equ 53          ; byte: and its IMRA bit
res_sb:
    dcb.b   54, 0
    even
; The cookie jar install_cookie makes where TOS has none.
res_jar:
    dcb.b   JAR_PAIRS*8, 0
    even
orig_hook:
    dc.l    0                      ; saved original handler at the hooked vector
resident_end:
    even
; Pad the cartridge image so its byte count stays even after firmware.py trims
; trailing zeros: the resident block ends in an all-zero dc.l (orig_hook) that
; gets trimmed, which can leave the last real byte at an even offset -> odd
; length -> firmware.py aborts and the build silently embeds a STALE cartridge.
; A non-zero word tail (outside the copied block) forces the trimmed size even.
    dc.w    $FFFF
