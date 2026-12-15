# MD/SideBlaster milestones

> **Delete this file once milestone 10 (the release) is in place.** It only
> exists to carry the work across sessions. Everything that lasts belongs in
> `AGENTS.md`, which already has a section for each piece.

MD/SideBlaster, formerly MD/Sidepad, is the gamepads with sound added. The
gamepads stay exactly as they are. What's new:

1. STE DMA sound for `_SND`-aware software on a plain ST.
2. OPL2/AdLib music for ported games. Since 2026-11-30 it's an OPL3 (stereo,
   18 channels, drums), asked for as well as the OPL2.
3. Orb, an OPL3 music demo with a sphere that moves to it.

The sound comes out of the ST's own hardware: the YM on an ST, the DMA on an
STE, Mega STE, TT or Falcon.

## Ground rules (from the brief)

- **Don't push, and commit only when asked.** The brief said to leave
  everything for review. Milestones 1 and 2 were committed on branch
  `sideblaster` on 2026-11-12, and the OPL3, the stream and Orb on
  2026-11-30, each time when asked.
- Follow the existing style, naming and structure, and keep changes minimal.
- Firmware in C with the Pico SDK. The ST side in C, with asm where needed,
  built with `STCMD_NO_TTY=1 stcmd ...`.
- New or heavily changed files carry `Copyright (C) 2026 Neil Rackett` and
  `SPDX-License-Identifier: GPL-3.0-or-later`.
- Test in Hatari or EmuMD first.
- **The hardware here is a Mega STE and a TT.** Both have real DMA, so
  BLASTER.PRG (milestone 1) stands aside on them, and the plain-ST path can
  be tested only in Hatari.

## Where things are

- **`AGENTS.md`:** "MD/SideBlaster DMA sound emulator" (milestone 1),
  "MD/SideBlaster OPL3" (milestones 2, 4 and 7) and "Orb, an OPL3 demo".
  These hold the details, the measurements and the lessons.
- **The Phase 1 plan and Phase 2 roadmap:**
  `~/.claude/plans/pasted-content-id-1187-md-sideblaster-crispy-pebble.md`.
- **The work is on branch `sideblaster`**, committed, not pushed or
  merged.

## Checks

Run all of these after any change:

| Command | What it checks |
| --- | --- |
| `make -C rp/test test` | the Xpad block, rumble, the OPL stream's timing and levels, and the notes (`ymconv`) (host) |
| `make -C target/atarist/blaster/test test` | the decoder and register model host tests (154 checks) |
| `make blaster-test` | builds BLASTER, DMATEST, SNDCLR, SBTEST and SBYM, then runs the Hatari matrix |
| `make emu-sbtest` | the OPL3 end to end in EmuMD (`emu/sbtest.sh`): detection, timing, stereo, drums, levels, exit without closing |
| `make emu-sbymtest` | the OPL on a plain ST in EmuMD, in real time (`emu/sbymtest.sh`): notes, an 8 kHz stream, the serial port left alone, the CPU bench; `TOS=…/tos104uk.img` for a TOS with no jar |
| `make emu-test` | pads and rumble end to end in EmuMD |
| `make demo` | Orb (`OPL3DEMO.TOS`) and its levels printer (`ORBLV.PRG`) |
| `cd target/atarist && STCMD_NO_TTY=1 ./build.sh $PWD all` | rebuilds the cartridge and `target_firmware.h` |
| `SKIP_VERSION_BUMP=1 ./build.sh pico_w debug <uuid>` | the device UF2, without bumping `version.txt` |

Things to watch:

- **The cartridge build must be run from `target/atarist`.** From the root,
  `firmware.py` can't find its file.
- **`build.sh` carries on after a failed compile.** It then checksums the old
  UF2, so check the timestamp on `rp/build/rp.uf2`.
- **EmuMD's headless mode fast-forwards**, and core 1 then falls behind:
  timing checks need `-- --fast-forward off` (see `AGENTS.md`).

## Reached

### 1. BLASTER.PRG: DMA emulation on a plain ST (done 2026-11-09, Hatari)

An AUTO TSR that makes a plain 68000 ST look as if it has STE DMA sound. It
passes DMATEST on the whole Hatari matrix and plays STDL's LOOPWAVE. Replay
costs 31.5% of the CPU in mono, 36.3% in stereo. See `AGENTS.md`.

### 2. The OPL pipeline (done 2026-11-10, EmuMD)

Core 1 renders into a ring in the window, and the resident copies it into
the DMA's buffer, paced by the ST. This was step 1, with emu8950 and a test
pattern; it was reworked by milestones 4 and 7.

### 4. OPL step 2: real music from the ST (done 2026-11-30, EmuMD)

- **Register writes and timing:** queued in the resident, sent once a tick
  with delay markers, and placed by the RP at a fixed latency, about 143 ms,
  anchored to what's being heard (`rp/src/sbstream.c`).
- **The status register is faked**, so AdLib and OPL3 detection pass.
- **A port shim:** `adlibOut`/`adlibIn` take `$388`-`$38B`.
- **A program that ends without closing** is closed by the resident.
- **Visualiser levels:** the RP analyses each 20 ms, and the resident hands
  over the record for what's being heard.
- **The `SBLA` cookie is now version 3**, documented in `blaster.h`.
- **Checks:** `emu/sbtest.sh` and the `sbstream` host test pass. A 55 s run
  of Orb in real time had no late writes.
- **Found and fixed on the way**, both of which would have hurt on hardware:
  - core 1's idle check wrapped unsigned and reset the chip mid-song;
  - its parser could swallow frames after a lost sample.

### 7. Drums, and the OPL3 (done 2026-11-30, EmuMD)

- **emu8950 is replaced by DOSBox's dbopl.** It's a full OPL3 (stereo, 4-op,
  8 waveforms, rhythm mode), rendering straight at 25,033 Hz.
- **Its C translation aborted on rhythm mode.** Fixed.
- **Its speed on the RP2040 is unknown**, which is milestone 3's question
  now.
- **RAM:** `.bss` ends at `0x2002b408`, after trimming lwIP's unused pbuf
  pool.

### Orb, the demo (done 2026-11-30, EmuMD)

- **The music:** an original 64-bar trance track in OPL3, composed in
  `tools/compose.py`.
- **The picture:** a dot sphere with surface waves, a glow, dust rings,
  gradients, beat flashes and 18 channel meters, all driven by the levels.
- **Speed in EmuMD:** about 26 fps on an 8 MHz STE and 33 on a Mega STE,
  which Orb switches to 16 MHz with its cache.
- **On a TT it uses TT Low's 256 colours**, with a smooth background in
  place of the raster, redrawing every frame in EmuMD. SBTEST passes there
  too.
- **Not yet run on hardware.**

### The OPL on a plain ST (done 2026-12-01, EmuMD)

- **The program chooses** with `adlibOpenAs` (`SBLA` version 4); `adlibOpen`
  is the DMA where there is one and the notes otherwise. No terminal setting.
- **Notes:** the OPL's three loudest voices as YM tones, drums as noise,
  written by the hook. About 1.5% of an 8 MHz ST.
- **A stream:** the real FM sound as samples through the YM's three
  volumes, from Timer A at the program's rate (2.4-19.8 kHz). 22% of an
  8 MHz ST at 6 kHz, 28% at 8, 35% at 10, 44% at 12.5. Timer D, and so the
  serial port and COMpad, are left alone.
- **A cookie jar on TOS 1.00-1.04**, so `SBLA` is found there.
- **Fixed on the way:** a session no longer re-sets the chip's rate (that
  stalled core 1 and cut a session's first 82 ms), and a slow start no
  longer moves the first note.
- **Not yet run on hardware**, and the device build has not been re-run
  since.

### 3. Hardware check on the Mega STE and TT (done 2026-12-13, hardware)

**So far, on the Mega STE (v2.0.0-v2.0.1):**
- **Stutter at any speed.** SBTEST passed every check, but showed a core 1 peak of 994 per mille and 20 sessions: the stream dropped and reopened. Firmware B (dbopl and `sound.c` at `-O2`, run from RAM) is the first try at a fix.
- **Silence with the cache on**, from the cache keeping copies of cartridge reads. The resident now turns the cache off for each tick (AGENTS.md, "The Mega STE cache").
- **Both were checked by tests built into the firmware for the purpose**, taken out again once they passed (AGENTS.md, "The built-in hardware tests (removed)"). `/SIDEBLASTER/RUNTESTS` on the SD card ran them at boot and logged to `/SIDEBLASTER/TESTLOG.TXT`. On a Mega STE, SBTEST ran at 8 MHz, then again at 16 MHz with the cache on.
- **Both fixed, by the built-in tests on firmware B** (two boots):
  - Every check passed at 8 MHz and at 16 MHz with the cache on.
  - Core 1 peaked at 496-506 per mille. Its slowest render was 49 samples a ms, against the DMA's 25: about twice what is needed, on SBTEST's music.
  - One session per program, no bad frames, no late writes.
  - Then 3 bombs, from running the tests out of CA_INIT. Fixed by launching them from `exec_os` instead. That passed on the Mega STE too, with a core 1 peak of 537 per mille and a slowest render of 46 samples a ms.

**On the TT (v2.0.1, the `exec_os` launch):** every SBTEST check passed, and it finished at the desktop with no bombs, as the Mega STE now does too.
- Core 1 peaked at 358 per mille, and its slowest render was 70 samples a ms.
- One session per program, no bad frames, no late writes.

**Orb (OPL3DEMO.TOS) sounds right on both**, the Mega STE at 16 MHz with the cache on, where it was silent before the cache fix.

**The pads and rumble work after Orb:** XPADVIEW showed the controller's inputs, and rumble worked. Not yet checked while the OPL is playing, since nothing here plays it and reads the pads at once; the first port that does (milestones 5 and 6) covers it.

By hand: flash a debug UF2 (`SKIP_VERSION_BUMP=1 ./build.sh pico_w debug <uuid>`),
ESC to the desktop, then:

1. **SBTEST.PRG:** its PASS lines, then the load and peak per mille.
   - The load is the number that matters. EmuMD runs core 1 as a host
     thread, so it can't measure it.
2. **OPL3DEMO.TOS (Orb):**
   - Does the music play cleanly for the whole song?
   - Watch the UART for `sound: closed` (a dropped stream).
   - ORBLV.PRG prints `late`, `bad` and `opens` from the RP's header.
     They should stay at 0, 0 and 1.
3. **The pads and rumble** still work with core 1 running.

**If the load is too high:**
- **Copy dbopl's hot code into RAM.** It runs from flash through a 16 KB
  cache that core 1 shares with Bluetooth on core 0.
- **Overclock.** The RP2040 has one clock, so this speeds up the whole chip.
  MD/Speccy and MD/DOOM run at 400 MHz, and their three changes all apply
  here:
  1. **Voltage before clock.** Set 1.30 V (`VREG_VOLTAGE_1_30`) **before**
     the clock, then allow 10 ms to settle. `main.c` sets the clock first,
     which is safe only at the default 1.10 V.
  2. **Bus timing.** Make `SAMPLE_DIV_FREQ` (in `constants.h`, now `1.f`) the
     clock divided by 225 MHz, so the cartridge bus PIO programs keep their
     timing.
  3. **Flash speed.** Set `PICO_FLASH_SPI_CLKDIV=4`, for both the firmware
     and `bs2_default`.

  **Neither of them runs the CYW43.** Its PIO SPI link is clocked from the
  system clock through a divider of 2, so at 400 MHz it would run 78% faster
  than now; set `CYW43_PIO_CLOCK_DIV_INT=4`. Then check that the terminal
  appears, that pads pair and reconnect after a power cycle, and that the
  joystick and rumble work. EmuMD has no clock.
- **Lower quality:** fewer channels for games that use few.
- **emu8950 back for OPL2-only programs.** It's in git history at
  `81691c8`.

**Latency** is about 143 ms. It could shrink with a smaller DMA buffer (now
82 ms) once the hardware shows how steady the hook is.

## To come

### 5. STDL forwards OPL writes to the cookie

In the sibling `atarist-stdl` repo:
- `STDL_OplWrite` uses `SBLA` (version 5, OPL2 flag) when it's there, and
  opens it in `STDL_OplReset`.
- A new `STDL_OplDelay(us)` lets a port mark its ticks. Omnispeak's service
  loop (`id_sd_stdl.c`) would call it once per 140/560 Hz tick.
- Omnispeak pins STDL as a submodule (v1.39.0 now), so it needs bumping
  to the STDL with this.

**Started 2026-12-14, uncommitted on branch `sideblaster` of `atarist-stdl`:**
- A first version had `STDL_OplReset` open SBLA with `adlibOpenAs(DMA)`
  when STDL's DMA was free, and the YM cover play otherwise. That left a
  game a choice of OPL music or its sound effects, never both. It also
  always ran at 25 kHz, which costs 6% of an 8 MHz STE.
- **So MD/SideBlaster changed first** (SBLA version 5, no compatibility
  kept, since nothing is published):
  - The DMA output plays at 6,258, 12,517 or 25,033 Hz, which cost 2.3%,
    3.6% and 5.7% of an 8 MHz STE.
  - A new mix output (`BLASTER_OUT_MIX`) gives mono bytes at the
    program's rate for its own mixer to read (`adlibRead`), and leaves
    the DMA alone.
  - SBTEST checks both, with a mixer of its own, and passes in EmuMD
    (`make emu-sbtest`).
- **Then STDL**, uncommitted on the same branch:
  - With voices open, `STDL_OplReset` opens the mix at the voice rate,
    and the voice mixer adds it as one more voice, at `STDL_OplVolume`
    (`Mix_VolumeMusic` sets it too).
  - Without voices, it opens the DMA at `STDL_OplRate` (12,517 by
    default).
  - Voices opened or closed mid-song move it between the two. The new
    session starts from a reset chip, so STDL keeps every register
    written and writes them again, key-ons last.
  - Otherwise the YM cover plays, as before.
  - The YM outputs aren't used: the YM stays STDL's (tones, effects,
    Keen's PC speaker in slot 9).
  - Host tests (`test_opl`, `test_voice`) and `make ci` pass.
  - OPLDEMO plays a hi-hat on the voices over the music. In EmuMD on
    an STE it reports "mixed with a hi-hat", and both are heard. On a
    plain ST it plays on the YM.
- Committed on STDL's `sideblaster` branch; Omnispeak calls
  `STDL_OplDelay` once a tick in `SD_STDL_VBL`'s burst (its
  `sideblaster` branch). Still to do: merge and tag STDL (v1.41.0), and
  point Omnispeak's submodule at the tag.

**Simplified 2026-12-14** (all three `sideblaster` branches), so a game
needs less to know, through STDL or not:
- `adlibOpenAs` while open moves the music to the new output and it
  carries on (no chip reset). STDL's register shadow, replay and
  "moving" flag went with it.
- `adlibRead` reads only RAM: the hook keeps a buffer full for it, as it
  does for the DMA. No supervisor mode, no Mega STE cache rule.
- The cookie is cut to what only the resident can do (version 2):
  `adlib_open`, `adlib_outb` and `adlib_inb` are inlines in `adlib.h`.
- The resident settles the rate; the RP takes it and says how big a
  level record is (`SOUND_HDR_LSH`). Nothing is reckoned on both sides,
  and STDL passes its rate through.
- Delays are held back until the next write, so a driver that calls
  `adlibDelay` every tick costs nothing on the ticks it writes nothing.
- The DMA copy uses `movem`: 4.5%, 2.8% and 2.0% of an 8 MHz STE at 25,
  12.5 and 6.25 kHz. The mix costs 4.1% with SBTEST's mixer (was 2.9%,
  reading the window in place).

### 6. Commander Keen 4-6 (Omnispeak) with the OPL

- **Run in EmuMD on 2026-12-14** from a 1.44 MB HD floppy on the Mega
  STE (`--fastfdc on --memsize 4`): logo, title and demo, with the FM
  music through the DMA at 12,517 Hz. Not yet on hardware.
- **Drums:** dbopl plays rhythm mode, so whether Keen uses it no longer
  matters.

### 8. The Multi-device backend for plain STs

BLASTER gets `backend_md` in place of the 68000 replay:
- **The RP's part:** the DMA stream's resampling, the downmix, Microwire, and
  the mix with the OPL.
- **The ST's part:** the Timer D ISR exchanges consumed input and YM values
  with the RP through ROM3 and ROM4, pipelined.
- **The goal:** cut BLASTER's 31-36% CPU, and give plain STs the OPL, through
  the YM.
- **Testing:** in Hatari or EmuMD as a plain ST only.

### 9. Phase 1 leftovers

- **Real software:** GEM sample players and STE tracker replays on BLASTER.
  Read `blaster_log` after each run.
- **MiNT and MagiC:** check that `$8`'s XBRA chain still reaches `SBLA`.
  This needs images.
- **Speed, if needed:** an asm fast path in the decoder.

### 11. MPU-401 and General MIDI through the OPL3 (after milestone 3)

MIDI from programs, played as General MIDI on the OPL3 we already run, as
a Sound Blaster's FM chip plays MIDI. From the review of xrip/pico-386 on
2026-12-13.
- **The RP's part:** Chocolate Doom's `i_oplmusic.c` (GPL-2.0-or-later, the
  project our dbopl comes from) turns MIDI events into OPL writes with a
  GENMIDI bank; Freedoom's `GENMIDI` (BSD) is about 12 KB. Voices are the
  OPL3's 18 channels. It adds almost no rendering cost, so it needs only
  core 1 keeping up with the OPL3 itself.
- **The ST's part:**
  - `midi_write(byte)` in `adlib.h`'s style, and an MPU-401 UART-mode shim on
    `$330`/`$331` for ported PC games;
  - optionally, hooks on BIOS `Bconout(3)` and XBIOS `Midiws`, so ST MIDI
    software plays through the cartridge. Programs that write the MIDI ACIA
    directly bypass them, as with `joyvec`.
  - MIDI goes through the same timed stream as OPL writes, with
    `adlib_delay_us`.
- **Not pico-386's way:** its sampled GM synth needs an RP2350, 16 MB of
  flash and a bank packed from Microsoft's `gm.dls`, which we can't ship.
  Its default synth is sine and noise, and its OPL is emu8950 without drums.
- **Testing:** an ST program that plays a short MIDI file through it, and an
  EmuMD recording checked as SBTEST's are.

### 10. Release (final milestone)

- **The product rename** is done: MD/Sidepad is MD/SideBlaster, at v2.0.0
  (2026-12-01).
- The store description (`desc/app.json`) still only describes the
  gamepads.
- **Decide whether Orb ships**, and where: the release page, or its own
  repo.
- The user reviews the branch, commits it and merges it. Merging to `main`
  publishes.
- **Delete this file.**

#### The hardware checklist before release

**Passed on 2026-12-15, every step, on the Mega STE and the TT**
(SBTEST from `58b14c8`; the firmware from `0ddadec`). Two pads paired
and survived both power cycles. Keen played with the pad over its FM
music. Simon's music on the OPL "sounds great", under its speech.

| SBTEST | core 1 peak | slowest render | sessions | late | bad |
| --- | --- | --- | --- | --- | --- |
| Mega STE, 8 MHz | 599 per mille | 41 samples a ms | 2 | 0 | 0 |
| Mega STE, 16 MHz, cache on | 599 (the first run's) | 41 | 7 (2 more than run 1's 5) | 0 | 0 |
| TT | 469 | 53 | 2 | 0 | 0 |

Core 1 has less headroom than at v2.0.1 (Mega STE 496-537 and 46-49,
TT 358 and 70), probably from the low-pass that the DMA's lower rates
and the mix now go through, which SBTEST plays. It still renders 1.6
(Mega STE) to 2.1 (TT) times as fast as the DMA needs. `sessions`
counts from power-on, so only the first run after it reads 2.

Built on 2026-12-15 from `sideblaster` at `0ddadec`, in
`build/hwtest/` (ignored by Git):

- `7795c766-…-v2.0.1.uf2`: a debug build, so the UART logs.
- `ST/`: SBTEST, SBYM, Orb (`OPL3DEMO.TOS`), ORBLV and XPADVIEW.
  SBTEST and SBYM write what they print to `SBTEST.LOG` and `SBYM.LOG`
  in the current folder as they end, and test a program that ends
  without closing themselves (SBEXIT is gone).
- `KEEN/`: Keen 4 from Omnispeak's `sideblaster` branch, built against
  STDL's `sideblaster` (STDL v1.40.1+), with the data. EmuMD showed it
  opening the OPL: `sound: open, output 1 at 12517 Hz`.

Do every step on the Mega STE and on the TT, with the debug probe on
the UART (115,200 baud). Watch it throughout for `sound: closed` (a
dropped stream) and anything unexpected. Note each result here.

**1. Boot and pads**
- [ ] Flash the UF2. The terminal appears, in colour, and in mono on
      the TT's mono monitor if you have one.
- [ ] A pad pairs. The countdown leaves for the desktop by itself.
- [ ] XPADVIEW shows the pad's inputs, and rumble works.
- [ ] **The pairing keys in flash** (AGENTS.md, "Unverified risk"):
      pair as many pads as you have, up to four. Power the ST off and
      on. The terminal must still appear, and the pads must reconnect
      without pairing again. Then `R`, pair them again, and power-cycle
      once more.

**2. The OPL, after the SBLA rework of 2026-12-14**
- [ ] SBTEST: every line PASS. Keep `SBTEST.LOG`. Note core 1's peak load
      (per mille), the slowest render (samples a ms; the DMA needs 25)
      and the longest without reading frames. `bad frames` must be 0,
      `sessions` 2 when it is the first thing run after power-on (its
      child's and its own; more means the stream dropped), and `late writes` under 4, as SBTEST checks. It tests
      the three DMA rates, and the mix with a mixer of its own, a note
      held across the move.
- [ ] Mega STE only: SBTEST again at 16 MHz with the cache on (set them
      in the control panel first). The same results. Rename the first
      `SBTEST.LOG` before, or the second run replaces it.
- [ ] Orb plays the whole song cleanly. The Mega STE sets 16 MHz and the
      cache itself. Then ORBLV: `late` 0, `bad` 0, `opens` 1.
- [ ] Optional, Mega STE at 8 MHz with the cache off, and the TT: SBYM.
      The notes and the 8 kHz stream on the YM should both be heard, with
      PASS lines. It is meant for a plain ST, which neither machine is.

**3. A real game: pads and the OPL together** (never checked yet)
- [ ] Keen 4 from `KEEN/`: the title's FM music plays through the DMA.
      Play a level with the pad. Movement, jumping and firing work while
      the music plays, with no stutter, and rumble works if Keen asks
      for it.
- [ ] The music carries on through the sound effects.
- [ ] Quit to the desktop. Nothing should be left playing.

**4. Optional: Simon** (`atarist-simon`, branch `midi-music`, its
`dist` with `DATA\DOSCD` and `MT_FM.IBK`)
- [ ] `SIMON.LOG` says `music on MD/SideBlaster's OPL, in the DMA's
      mix`. The intro's music plays under the speech and the effects.
      Note its level against the speech: in EmuMD it is quiet.

If anything fails, keep the UART log and a photo of the screen. The
build stays unreleased until it passes.

## Later options (not milestones)

- **Two YM channels for a stream**, as md-doom's table does, would save
  about 24 cycles a sample (about 3% at 8 kHz), for coarser steps.
- **Orb on faster machines:** more points on a Mega STE or TT, which have
  the time for them.

## Open issues and unrelated findings

- **atarist-xpad** has the same cookie jar bug as the one fixed here, in
  `src/xpad_provider.c`. It has been reported, not changed.
- **`AGENTS.md`** still gives `.bss` as ending at `0x20027574` in "Multiple
  pads". It now ends at `0x2002b408`.
- **`rp/src/emul.c:86`** cites `target/atarist/src/inc/sidepad_cmds.s`,
  which doesn't exist. The ids are in `userfw.s`.
- **BLASTER's known limitations** are listed in `AGENTS.md`.
