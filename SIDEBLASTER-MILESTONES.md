# MD/SideBlaster milestones

> **Delete this file once milestone 10 (the release) is in place.** It only
> exists to carry the work across sessions. Everything that lasts belongs in
> `AGENTS.md`, which already has a section for each piece.

MD/SideBlaster is MD/Sidepad with sound added. The gamepads stay exactly as
they are. Two things are new:

1. STE DMA sound for `_SND`-aware software on a plain ST.
2. OPL2/AdLib music for ported games.

The sound comes out of the ST's own hardware: the YM on an ST, the DMA on an
STE or Mega STE.

## Ground rules (from the brief)

- **Don't push, and commit only when asked.** The brief said to leave
  everything for review. Milestones 1 and 2 were committed on branch
  `sideblaster` on 2026-11-12, when asked.
- Follow MD/Sidepad's style, naming and structure, and keep changes minimal.
- Firmware in C with the Pico SDK. The ST side in C, with asm where needed,
  built with `STCMD_NO_TTY=1 stcmd ...`.
- New or heavily changed files carry `Copyright (C) 2026 Neil Rackett` and
  `SPDX-License-Identifier: GPL-3.0-or-later`.
- Test in Hatari or EmuMD first.
- **The only hardware here is a Mega STE.** It has real DMA, so BLASTER.PRG
  (milestone 1) stands aside on it, and the plain-ST path can be tested only
  in Hatari.

## Where things are

- **`AGENTS.md`:** "MD/SideBlaster DMA sound emulator" (milestone 1) and
  "MD/SideBlaster OPL2" (milestone 2). These hold the details, the
  measurements and the lessons.
- **The Phase 1 plan and Phase 2 roadmap:**
  `~/.claude/plans/pasted-content-id-1187-md-sideblaster-crispy-pebble.md`.
- **The work is on branch `sideblaster`**, committed but not pushed or
  merged.

## Checks

Run all of these after any change:

| Command | What it checks |
| --- | --- |
| `make -C rp/test test` | the Xpad block and rumble host tests |
| `make -C target/atarist/blaster/test test` | the decoder and register model host tests (154 checks) |
| `make blaster-test` | builds BLASTER, DMATEST, SNDCLR and SBTEST, then runs the Hatari matrix |
| `make emu-test` | pads and rumble end to end in EmuMD |
| `cd target/atarist && STCMD_NO_TTY=1 ./build.sh $PWD all` | rebuilds the cartridge and `target_firmware.h` |
| `make debug` | the device UF2 |

Two things to watch with the builds:

- **The cartridge build must be run from `target/atarist`.** From the root,
  `firmware.py` can't find its file.
- **`build.sh` carries on after a failed compile.** It then checksums the old
  UF2, so check the timestamp on `rp/build/rp.uf2`.

## Reached

### 1. BLASTER.PRG: DMA emulation on a plain ST (done 2026-11-09, Hatari)

This is Phase 1: an AUTO TSR in `target/atarist/blaster/` that makes a plain
68000 ST look as if it has STE DMA sound.

- **Install:**
  - Ptermres, with XBRA on every vector it hooks.
  - It sets `_SND` bit 1. On TOS 1.00 to 1.04, which have no cookie jar, it
    creates one and clears it again on reset. `_MCH` is left alone.
  - It publishes the `SBLA` API cookie, version 1, backend 0.
  - It refuses on a non-68000, on real DMA hardware, when `_SND` already has
    DMA, and when it is already installed.
- **Bus errors:** it hooks `$8` and emulates the faulting instruction for
  `$FF8900-$FF8925` against a register model. That model covers latching,
  Microwire and Timer A events. Forms it doesn't handle are logged in
  `blaster_log`, and the program bombs, as it would on a plain ST.
- **Replay:** Timer D at 6269 Hz through the YM's three channels.
- **Tests:** DMATEST passes on the whole Hatari matrix:
  - ST on TOS 1.02, with a warm reset;
  - ST on TOS 1.04, with BLASTER run twice;
  - ST on EmuTOS;
  - the STE reference, on TOS 1.62;
  - the STE twice more, with BLASTER standing aside.
- **Real software:** STDL's `LOOPWAVE.TOS` plays and finishes.
- **Measured:**
  - replay costs 31.5% of the CPU in mono and 36.3% in stereo;
  - a register write costs about 4,900 cycles;
  - a counter read costs about 5,100 cycles.

### 2. OPL2 step 1: the pipeline, with a test pattern (done 2026-11-10, EmuMD)

- **Core 1** starts on the way to the desktop and runs emu8950, md-doom's
  copy.
- **The ring:** it renders 25,033 Hz, 8-bit mono into an 8 KB ring at
  `$FA2800`, with its header at `$FA2400`.
- **The resident** in `userfw.s`:
  - publishes `SBLA` version 2 (backend 1, OPL2 flag) with `adlibOpen` and
    `adlibClose`;
  - while a program has the device open, copies the ring into a 2 KB RAM
    buffer that the STE DMA loops over;
  - reports its read position in `APP_SB_STREAM` (`$5852`) frames, so the ST's
    clock paces the RP.
- **The test pattern:** the RP plays an A major arpeggio while the device is
  open.
- **Verified in EmuMD:** SBTEST.PRG gives the arpeggio at 440, 552, 656 and
  880 Hz, 250 ms a note, for exactly its 10 s. `make emu-test` still passes,
  and the device's debug UF2 builds.
- **A fix made along the way:** the old `install_xpad_cookie` treated the jar's
  terminator as a free count. It is now `install_cookie`, which counts the
  entries.

## To come

### 3. Measure step 1 on the Mega STE (next; needs the hardware)

1. Flash the debug UF2:
   `dist/7795c766-c5a8-4607-bc7d-01c55e03d300-v1.5.0.uf2`.
2. ESC to the desktop.
3. Run `target/atarist/blaster/dist/SBTEST.PRG`.

**What to expect:** the arpeggio for 10 s, then `SBTEST-DONE 0`. Each second
it prints core 1's load and peak, per mille, and the UART logs them too. The
load is not known yet: EmuMD runs core 1 as a host thread, so its figures mean
nothing.

**Measure several builds in one session.** Prepare them together and note
SBTEST's load and peak for each:

| Build | What changes | What it tells us |
| --- | --- | --- |
| A | nothing: 225 MHz, as built | the baseline |
| B | emu8950's inner loops copied into RAM | what running from flash costs |
| C | the plain renderer, with rhythm mode on | whether the drums can come cheaply (milestone 7) |
| D | 400 MHz, or 300 MHz (see below) | what an overclock buys |

- **Build B.** The asm loops are in `.text.slot_render_asm`, and
  `slot_render.cpp` is in flash too. So they run through the 16 KB XIP cache,
  which core 1 shares with Bluetooth on core 0. Copying them into RAM costs a
  few KB of RAM and no change of clock.
- **Build C** needs `EMU8950_LINEAR`, `EMU8950_SLOT_RENDER` and
  `EMU8950_NO_PERCUSSION_MODE` off, and `sound.c` calling `OPL_calc_buffer`
  (int16) in place of `OPL_calc_buffer_linear` (int32).

**What the figures decide:**
- the latency, now about 120 ms (a 2 KB DMA buffer plus 1 KB of lead);
- how to do the drums (milestone 7);
- whether to overclock at all.

**Overclocking, if it is needed.** The RP2040 has one system clock, so this
speeds up the whole chip, not core 1 alone. MD/Speccy and MD/DOOM run at
400 MHz, and the three things they change all apply here:
1. **Voltage before clock.** Set 1.30 V (`VREG_VOLTAGE_1_30`) **before** the
   clock, then allow 10 ms for it to settle. `main.c` sets the clock first,
   which is safe only at the default 1.10 V.
2. **Bus timing.** Make `SAMPLE_DIV_FREQ` (in `constants.h`, now `1.f`) the
   clock divided by 225 MHz. The cartridge bus PIO programs then keep their
   timing.
3. **Flash speed.** Set `PICO_FLASH_SPI_CLKDIV=4`, for both the firmware and
   `bs2_default`.

**What's new here is the radio.** Neither MD/Speccy nor MD/DOOM runs the
CYW43.
- Its PIO SPI link is clocked from the system clock through a divider of 2, so
  at 400 MHz it would run 78% faster than it does now.
- Setting `CYW43_PIO_CLOCK_DIV_INT=4` keeps it at or below today's speed.
- Then check on hardware:
  - the terminal appears;
  - pads pair, and reconnect after a power cycle (which writes the pairing
    keys to flash);
  - the joystick and rumble work.
- EmuMD has no clock, so it can't test any of this.

Also check that the pads and rumble still work with core 1 running.

### 4. OPL2 step 2: real music from the ST

- **Register writes:**
  - `adlibWrite` queues them in the resident's RAM;
  - the hook sends them as stream frames;
  - core 1 applies them.
  - The hook stays the only sender of ROM3 frames.
- **Tick markers:** `adlibDelay` puts markers in the queue, and the RP applies
  writes at a fixed latency, so the music's timing survives the 50 Hz hook.
- **A faked OPL status register on the ST**, with timers, so that AdLib
  detection code passes.
- **An `outp`/`inp` shim for `0x388`/`0x389`**, beside `adlibWrite` and
  `adlibStatus`.
- **Remove the test pattern.**
- **Guard rhythm mode until the drums are done.** In our build
  (`EMU8950_NO_PERCUSSION_MODE`), a write to `$BD` with bit 5 set hits an
  assert.
  - In EmuMD, that stops the emulator.
  - Device builds have `NDEBUG`, so there the drum key bits switch on ordinary
    operators, which play wrong tones.
  - So clear bit 5 before a write reaches emu8950.
- **Keep timer writes (`$02` to `$04`) on the ST.** Our emu8950 is built with
  `EMU8950_NO_TIMER`, and prints a warning each time a timer starts; that print
  would run on core 1. The ST fakes the status register anyway.
- **Stop the DMA when a program exits without closing the device.** Today it is
  left running.
- **Tighten the latency**, based on milestone 3's figure.
- **A test:** extend SBTEST, or add a small player, so EmuMD and the Mega STE
  can check real register writes.

### 5. STDL forwards OPL writes to the cookie

In the sibling `atarist-stdl` repo, `STDL_OplWrite` uses the `SBLA` cookie
when it has the OPL2 flag.

### 6. Commander Keen 4-6 (Omnispeak) on the Mega STE

This is the first real-world test.

**Check first** whether Keen's music turns on rhythm mode: scan its music for
writes to `$BD` with bit 5 set.
- If it does, milestone 7 (the drums) comes before this one.
- If not, the drums can wait.

### 7. Drums: the OPL2's rhythm mode

Rhythm mode (`$BD` bit 5) is the only part of the OPL2 still missing.

- **Already working:** the nine melodic channels; both operator connections,
  with feedback; the four waveforms; vibrato and tremolo depth; key scaling;
  note select.
- **Not supported:** CSM speech mode. Games don't use it.

**Why it's missing.** We use rp2040-doom's fast renderer, which renders one
operator at a time across a whole block of samples. The drums can't work that
way:
- the hi-hat, snare and cymbal share a noise generator;
- the hi-hat and cymbal mix each other's phase;
- the snare's phase comes from the hi-hat's.

So they have to be computed together, a sample at a time. Doom's music doesn't
use rhythm mode, so rp2040-doom left it out. The plain renderer in the same
`emu8950.c` has it.

**Two ways to add it.** Milestone 3's build C decides between them.
1. **Switch to the plain renderer.**
   - It needs build flags and one changed call (see build C).
   - It gives the complete OPL2, with almost no new code.
   - But it renders every operator a sample at a time. Take it if it fits on
     core 1.
2. **Add the drums to the fast renderer.**
   - The melodic channels stay fast.
   - The bass drum is channel 7 at double level, and the tom is a single plain
     operator.
   - The hi-hat, snare and cymbal need a new sample-by-sample loop in C, with
     an envelope that matches `slot_render`'s.
   - It's a few hundred lines, tested on the host against the plain renderer
     with the same register writes.

**Either way, rebalance the mix.** Drums play at full level where melodic
channels are halved, so with `MUSIC_SHIFT` at 6 the 8-bit output would clip.

### 8. The Multi-device backend for plain STs

Phase 2 of the DMA side. BLASTER gets `backend_md` in place of the 68000
replay.

- **The RP's part:** it does the DMA stream resampling, the downmix, Microwire
  volume and tone, and the mix with the OPL2.
- **The ST's part:** the Timer D ISR forwards consumed input through ROM3 reads
  and takes the previous tick's three `$FF8800` longwords from ROM4, pipelined.
  The choice between a ROM4 ring and a self-advancing port is still open.
- **The goal:** cut BLASTER's 31-36% CPU, and give plain STs the OPL2, through
  the YM.
- **Testing:** in Hatari or EmuMD as a plain ST only. The Mega STE can't test
  it.

### 9. Phase 1 leftovers

- **Real software:**
  - GEM sample players and STE tracker replays on BLASTER (the user picks the
    titles);
  - read `blaster_log` after each, and add any forms it shows.
- **MiNT and MagiC:**
  - check that `$8`'s XBRA chain still reaches `SBLA` after they boot;
  - this needs images, and none are here.
- **If register access is too slow:** an asm fast path for `move.b/w` from Dn
  or `#imm` to and from abs.w, and a byte fast path in the register model.

### 10. Release (final milestone)

- **Decide on the product rename** in `desc/app.json`, the README and the
  CHANGELOG. This is the user's decision, and it is still open.
- Bump `version.txt`.
- The user reviews the branch, commits it and merges it. Merging to `main`
  publishes.
- **Delete this file.**

## Later options (not milestones)

- **OPL-to-YM register translation** as a zero-CPU fallback. STDL already has
  `stdl_opl.h`.

## Open issues and unrelated findings

- **atarist-xpad** has the same cookie jar bug as the one fixed here, in
  `src/xpad_provider.c`. It has been reported, not changed.
- **`AGENTS.md`** still gives `.bss` as ending at `0x20027574` in "Multiple
  pads". It now ends at `0x20029a90`.
- **`rp/src/emul.c:86`** cites `target/atarist/src/inc/sidepad_cmds.s`, which
  doesn't exist. The ids are in `userfw.s`.
- **BLASTER's known limitations** are listed in `AGENTS.md`:
  - the YM belongs to the replay while it plays;
  - long Timer A handlers stall it;
  - the serial port is unavailable during playback;
  - there is no GPIP7;
  - the output runs 0.17% fast.
