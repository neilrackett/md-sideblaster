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
XBIOS_Kbdvbase      equ 34          ; trap #14 -> KBDVECS pointer in d0
KBDVECS_JOYVEC_OFF  equ 24          ; joyvec field within KBDVECS (offset 24!)
KBDVECS_MOUSEVEC_OFF equ 16         ; mousevec field within KBDVECS
VBL_VECTOR          equ $70         ; .l  level-4 (VBL) autovector
ETV_TIMER_VECTOR    equ $400        ; .l  etv_timer subroutine vector (every 4th Timer C tick, 50 Hz)
BT_JOY_BYTE         equ $FA201F     ; LSB of shared-var slot 3 (RP writes it)
HOOK_FLAG_ADDR      equ $FA202B     ; LSB of shared-var slot 6: 0 = VBL ($70), 1 = ETV ($400)
XPAD_FLAG_ADDR      equ $FA2033     ; LSB of shared-var slot 8: 1 = publish the Xpad cookie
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

; MD/SideBlaster's OPL2. The RP renders it on core 1 into a ring in the
; window; the hook copies it into a RAM buffer the STE's DMA loops over,
; and tells the RP how far it has read, which is what paces the RP. These
; must match rp/src/include/sound.h.
SB_HEADER           equ $FA2400     ; SOUND_HEADER_OFFSET
SB_HDR_MAGIC        equ 0           ; word: SB_MAGIC once core 1 is running
SB_HDR_WRITE        equ 4           ; word: ring offset rendered up to
SB_MAGIC            equ $5342       ; 'SB'
SB_RING             equ $FA2800     ; SOUND_RING_OFFSET
SB_RING_SIZE        equ $2000       ; SOUND_RING_SIZE
APP_SB_STREAM       equ $5852       ; payload: the ring offset read up to
SB_DMA_SIZE         equ 2048        ; the RAM buffer: 82 ms at 25,033 Hz
SB_DMA_MODE         equ $82         ; mono, 25,033 Hz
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
    movem.l d0-d4/a0-a3, -(sp)

    ; Malloc a RAM block for the resident handler + its state, and the
    ; OPL2's DMA buffer after it when there is to be one (d4: its size,
    ; or 0). d4 survives the trap.
    bsr     sb_wanted
    move.l  #(resident_end-resident_start), d0
    add.l   d4, d0
    move.l  d0, -(sp)
    move.w  #GEMDOS_Malloc, -(sp)
    trap    #1
    addq.l  #6, sp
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
    move.l  #XPAD_BLOCK, d1         ; nowhere to copy it: the window itself
    move.l  #XPAD_COOKIE, d2
    bsr     install_cookie

.uf_exit:
    movem.l (sp)+, d0-d4/a0-a3
    rts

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
; Silently does nothing when there is no jar at all (TOS before 1.06) or
; no room in it. In: d1 = value, d2 = id. Clobbers d0/d3/a0, saved by the
; installer.
; -----------------------------------------------------------------------
install_cookie:
    move.l  P_COOKIES.w, d0
    beq.s   .ic_done                ; no jar: nothing we can do from here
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
; Is there to be an OPL2 this session? Only with the RP's core 1 running
; (the window header's magic) and DMA sound to play it through (_SND bit
; 1, which TOS sets on an STE or Mega STE). Out: d4 = the DMA buffer's
; size, or 0. Clobbers d0/a0.
; -----------------------------------------------------------------------
sb_wanted:
    moveq   #0, d4
    cmp.w   #SB_MAGIC, SB_HEADER+SB_HDR_MAGIC
    bne.s   .sw_done
    move.l  P_COOKIES.w, d0
    beq.s   .sw_done
    move.l  d0, a0
.sw_scan:
    move.l  (a0), d0
    beq.s   .sw_done
    cmp.l   #SND_COOKIE, d0
    beq.s   .sw_snd
    addq.l  #8, a0
    bra.s   .sw_scan
.sw_snd:
    btst    #SND_DMA8, 7(a0)        ; the value's low byte
    beq.s   .sw_done
    move.l  #SB_DMA_SIZE, d4
.sw_done:
    rts

; -----------------------------------------------------------------------
; Set the OPL2 up in the RAM block a3: the DMA buffer is the SB_DMA_SIZE
; bytes after it, the API's entry points become addresses in the block,
; and the SBLA cookie points at the API. Clobbers d0-d3/a0-a1.
; -----------------------------------------------------------------------
sb_install:
    lea     (res_sb-resident_start)(a3), a0
    move.l  a3, d0
    add.l   #(resident_end-resident_start), d0
    move.l  d0, SB_BUF(a0)
    lea     (res_api-resident_start)(a3), a1
    lea     (sb_write-resident_start)(a3), a0
    move.l  a0, API_WRITE(a1)
    lea     (sb_status-resident_start)(a3), a0
    move.l  a0, API_STATUS(a1)
    lea     (sb_open-resident_start)(a3), a0
    move.l  a0, API_OPEN(a1)
    lea     (sb_close-resident_start)(a3), a0
    move.l  a0, API_CLOSE(a1)
    lea     (sb_delay-resident_start)(a3), a0
    move.l  a0, API_DELAY(a1)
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
    bsr     do_inject
    bra     res_chain

    even
; etv_timer ($400) entry: TOS calls this at 50 Hz, from every fourth Timer C
; tick. Inject, then fall through to the chain.
resident_etv_start:
    movem.l d0-d7/a0-a6, -(sp)
    bsr     do_inject

; Shared chain tail: restore registers and jump to the saved original handler.
; `push orig; rts` is valid for the $70 autovector (orig rte's the interrupt
; frame) and the $400 subroutine (orig rts's back to TOS' MFP ISR, which rte's).
res_chain:
    movem.l (sp)+, d0-d7/a0-a6
    move.l  orig_hook(pc), -(sp)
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
; do_sb — the OPL2's half of the tick. While a program has the device
; open, start the DMA looping over the RAM buffer, then on every tick
; refill what it has played since the last one from the RP's ring, as
; much as the RP has rendered, and tell the RP how far we have read. The
; RP renders ahead of that, so this is what paces it. Only the hook
; touches the DMA or sends to the RP: the API (below) only sets flags,
; so it can be called from user mode, and frames never interleave.
; Free to clobber registers: do_inject's callers saved them all.
do_sb:
    lea     res_sb(pc), a2
    tst.l   SB_BUF(a2)
    beq     .ds_done                ; no OPL2 this session
    move.b  SB_WANT(a2), d0
    cmp.b   SB_RUN(a2), d0
    beq.s   .ds_steady
    move.b  d0, SB_RUN(a2)
    tst.b   d0
    bne.s   .ds_start
    clr.b   DMA_CTRL.w              ; closed: stop, and the RP stops too
    rts                             ; once our frames stop

.ds_start:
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
    move.w  SB_HEADER+SB_HDR_WRITE, d0
    and.w   #(SB_RING_SIZE-4), d0
    move.w  d0, SB_R(a2)            ; read from where the RP has got to
    bra     .ds_report

.ds_steady:
    tst.b   d0
    beq     .ds_done                ; closed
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
    beq.s   .ds_report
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

.ds_report:
    lea     res_sb_frame(pc), a1
    move.w  SB_R(a2), 8(a1)
    bsr.s   res_send
.ds_done:
    rts

    even
; The OPL2's API, which the SBLA cookie's struct points at (fixed up to
; addresses in the RAM block by sb_install). C's calling convention:
; arguments on the stack, as longs, result in d0, d0-d1/a0-a1 free.
; They only touch RAM, so a program can call them from user mode; the
; hook does the rest.
sb_open:
    lea     res_sb(pc), a0
    st      SB_WANT(a0)
    moveq   #0, d0
    rts

sb_close:
    lea     res_sb(pc), a0
    sf      SB_WANT(a0)
    rts

; Register writes, the status register and delays: the next step. For now
; the RP plays a test pattern while the device is open.
sb_write:
sb_delay:
    rts

sb_status:
    moveq   #0, d0
    rts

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
; target/atarist/blaster/src/blaster.h at version 2: the same cookie as
; the DMA emulator's, which on a plain ST is the one that answers. The
; entry points are filled in by sb_install.
API_WRITE           equ 12
API_STATUS          equ 16
API_OPEN            equ 28
API_CLOSE           equ 32
API_DELAY           equ 36
res_api:
    dc.l    SBLA_COOKIE             ; magic
    dc.w    2                       ; version
    dc.w    1                       ; backend: the Multi-device
    dc.l    2                       ; flags: OPL2
    dc.l    0, 0                    ; adlibWrite, adlibStatus
    dc.l    0, 0                    ; stats, log: the emulator's, not ours
    dc.l    0, 0, 0                 ; open, close, delay
    even
; do_sb's state, at these offsets from res_sb.
SB_BUF              equ 0           ; long: the DMA buffer, 0 = no OPL2
SB_W                equ 4           ; word: buffer offset written up to
SB_R                equ 6           ; word: ring offset read up to
SB_WANT             equ 8           ; byte: a program has it open
SB_RUN              equ 9           ; byte: the DMA is playing it
res_sb:
    dc.l    0
    dc.w    0, 0
    dc.b    0, 0
    even
res_sb_frame:
    dc.w    APP_SB_STREAM, 6, 0, 0  ; command, size, token (unused)
    dc.w    0                       ; ring offset read up to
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
