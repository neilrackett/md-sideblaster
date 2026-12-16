---
name: sideblaster
description: Add AdLib, Sound Blaster FM (OPL2/OPL3) or General MIDI music to Atari ST, STE, Mega STE, TT or Falcon software through MD/SideBlaster's SBLA cookie, with STDL or without it. Use when porting a PC game's AdLib, Sound Blaster or MPU-401 music to the Atari; when wiring an engine's OPL register writes to adlib.h or STDL_OplWrite; when choosing where the music is heard (the DMA, the YM's notes, a YM sample stream, or the program's own mixer); when mixing the OPL under a game's sound effects; when driving a visualiser from the OPL's levels; or when testing OPL music in EmuMD. Covers the two routes, timing the writes, the outputs, MIDI, loudness, the pitfalls earlier ports hit, and the test loop.
---

# MD/SideBlaster: OPL3 and MIDI music for Atari software

MD/SideBlaster is a Multi-device cartridge app. The RP2040 in the
cartridge port plays a real OPL3 (DOSBox's dbopl), and the sound comes
back to the ST. The ST does no synthesis. A program queues register
writes and says how time passes between them; the resident's hook sends
them to the RP; the RP plays each write at its exact time and returns
the sound. Programs find it as the `SBLA` cookie: version 2 or later
with `BLASTER_FLAG_OPL2` has the OPL, and version 3 adds MIDI.

This is the short version, for working in a program that uses it. Paths
are relative to an md-sideblaster checkout
(<https://github.com/neilrackett/md-sideblaster>).
`target/atarist/blaster/src/blaster.h` is the ABI, and the comment at
the top of `adlib.h` beside it is the porting guide.

**Which job is this?**

- A program on STDL (SDL 1.2-style, or STDL's SDL2 add-on) with OPL2
  music: [With STDL](#with-stdl).
- Anything else, or the OPL3's second bank, or MIDI:
  [With adlib.h](#with-adlibh).
- A PC game that sends General MIDI to an MPU-401:
  [General MIDI](#general-midi).
- Gamepads as well: [Xpad](#xpad).
- Changing MD/SideBlaster itself (the resident, the RP, the API): not
  this skill. Read `AGENTS.md` at the root of this repository, and treat
  `blaster.h` as a published ABI.

## Choosing the route

| | STDL | adlib.h |
| --- | --- | --- |
| Registers `$000-$0FF` (OPL2) | `STDL_OplWrite` | `adlib_write` |
| Registers `$100-$1FF` (OPL3) | no: it takes a `uint8_t` | `adlib_write` |
| MIDI | no | `midi_write`, or the MPU-401 shim |
| No MD/SideBlaster | a three-voice YM cover | nothing: the program's own fallback |
| Under sampled effects | automatic with STDL's voices, or `STDL_OplOwnMix` | `ADLIB_OUT_MIX` and `adlib_read` |
| Visualiser levels | `adlib_levels()` (include adlib.h for that alone) | `adlib_levels()` |

Don't mix the routes in one program: both would open the same chip.

Whichever route, these hold:

- **Latency is about 143 ms**, from a write's time to its being heard.
  It is constant, so music keeps its timing. Pictures that follow the
  music should read the levels, not the time of the write.
- **Every call but `adlib_init` only touches RAM**, so user mode, the
  main line or an interrupt may call it. `adlib_init` reads the cookie
  jar through `Supexec`: call it from the main line.
- **Write from one context.** The queue has one producer. Writes and
  delays from the main line and an interrupt at once can interleave.
- **About 2,000 writes and delays between two hook ticks (20 ms)** fit
  the queue; past that they are dropped. A whole instrument set-up is a
  few hundred.
- **The resident's hook must run.** It sends the queue from the ETV
  timer (`$400`, the default) or the VBL (`$70`), whichever the user
  chose. A program that takes `$400`, Timer C or `$70` without chaining
  stops the music, and the pads with it. Chain to the old vector.

## With STDL

STDL v1.42.0 or later. Nothing to add to the project.
`include/stdl/stdl_opl.h` is the API, and the STDL skill's sound
section has the rest.

1. `STDL_OplReset()` from the main line, at start. It opens MD/SideBlaster
   where there is one, and the YM cover where not. `STDL_OplIsFM()` then
   says which.
2. The engine's chip-write function calls `STDL_OplWrite(reg, val)`.
3. `STDL_OplDelay(us)` once a driver tick, whether it wrote or not.
   See [Timing](#timing).
4. Where it is heard:
   - With STDL's voices open (`STDL_OpenVoices`, SDL_mixer's chunks),
     it is mixed into them as one more voice, at `STDL_OplVolume(0-64)`.
     `Mix_VolumeMusic` sets that too.
   - Without the voices, it takes the DMA at `STDL_OplRate(hz)`'s
     nearest of 6,258, 12,517 (the default) and 25,033 Hz.
   - With a mixer of the program's own, call `STDL_OplOwnMix(hz)` before
     `STDL_OplReset`. Then call `STDL_OplRead(dst, frames)` for every
     frame played, muted or not.
   - With `STDL_OpenAudio` or `STDL_PlaySample` holding the DMA and no
     `STDL_OplOwnMix`, the cover plays.
5. `STDL_OplReset()` at the end as well.

`STDL_OplReset` closes and reopens: a new session and a reset chip.
Between songs, or on a pause, key the voices off with writes instead.
SDLPoP's `opl_silence` does it, in `src/midi.c`.

## With adlib.h

1. **Copy `blaster.h` and `adlib.h`** from `target/atarist/blaster/src/`
   into the program. Both are BSD-2-Clause, so any licence can take
   them. A newer resident serves an older copy, because the checks are
   `>=`. Copy them again for new calls (`midi_write` needs version 3's).
2. **In one source file, `#define ADLIB_IMPLEMENTATION`** before
   including `adlib.h`. Include it plainly everywhere else.
3. **`adlib_init()` once at start.** 0 means there is no OPL; keep the
   program's own fallback for that.
4. **`adlib_open()` before playing**, and `adlib_close()` when done.
   `adlib_open()` is the DMA where `_SND` has it, and the YM's notes
   where not. `adlib_open_as(out, hz)` chooses: see [Outputs](#outputs).
5. **The engine's chip-write function calls `adlib_write(reg, val)`.**
   `$000-$0FF` is the first bank, `$100-$1FF` the OPL3's second.
6. **`adlib_delay_us(us)` once a driver tick.** See [Timing](#timing).

A program that ends without closing is closed for it: the hook notices
when the opener's parent runs again. A TSR that plays from interrupts
after `Ptermres` is closed the same way.

## Wiring the writes

- **Find the engine's one chip-write function.** Most have one: id's
  `alOut`, Chocolate Doom's OPL driver, SDLPoP's `opl_write_reg`. It
  becomes `adlib_write` or `STDL_OplWrite`.
- **Raw port I/O** (`$388`-`$38B`, or a Sound Blaster's `$220`-`$22B`):
  map the compiler's port calls onto `adlib_outb`/`adlib_inb`, which
  take the PC's port numbers.

  ```c
  #define outp(port, val) adlib_outb(port, val)      /* Watcom, MSC */
  #define inp(port) adlib_inb(port)
  #define outportb(port, val) adlib_outb(port, val)  /* Borland */
  #define inportb(port) adlib_inb(port)
  ```

- **Delete the delay loops** after each write and status read. Writes
  are queued, so they only cost the ST time.
- **Delete any OPL emulator** in the port. Replace its backend with one
  that writes the chip. Chocolate Doom's port adds an `opl_driver_t`
  beside the library's others.
- **Send the instrument registers** (`$20`, `$40`, `$60`, `$80`, `$E0`,
  `$C0`). An earlier YM-only port may filter them out, because a cover
  ignores timbre. A real OPL is silent without them.
- **AdLib detection works as on a PC**, even before opening. The status
  fakes the timers from register 4.
- **`-mshort` is fine**: arguments are widened in `adlib.h`.

## Timing

A PC driver ran from the PC's timer, and every write took effect as it
was made. Here the program must say how time passes.

- **One delay per driver tick, whether it wrote or not**: an IMF player
  at 560 Hz delays 1,786 us a tick, and Doom's music at 140 Hz delays
  7,143 us. Omnispeak works its tick out from the game's PIT divisor.
- **Ticks may run in a burst** from a VBL or a 50 Hz timer: each tick's
  writes, then its delay. They are played as far apart as the delays
  say.
- **Carry the remainder** when a tick isn't whole microseconds, so the
  music doesn't drift. OpenTyrian does:

  ```c
  owed += 2000000;                    /* two of LDS's ticks, in us */
  STDL_OplDelay(owed / LDS_UPDATE_2_RATE);
  owed %= LDS_UPDATE_2_RATE;
  ```

- **One timeline.** Events from several tracks must be merged into time
  order first; a write can't be placed in the past.
- **A driver that never delays still plays.** Its writes are grouped to
  the hook's 20 ms ticks.

## Outputs

`adlib_open_as(out, hz)` returns the rate played at, or -2 where that
output isn't available. Called while open, it moves the music without a
break. The costs are on an 8 MHz ST.

| Output | Machines | Heard as | Costs |
| --- | --- | --- | --- |
| `ADLIB_OUT_DMA` | STE, Mega STE, TT, Falcon | stereo, at the nearest of 6,258, 12,517 and 25,033 Hz (0 is 25,033; a Falcon has no 6,258) | 2.0%, 2.8%, 4.5%; it takes the DMA |
| `ADLIB_OUT_YM` | any | the three loudest voices as YM notes, and rhythm noise | about 1.5% |
| `ADLIB_OUT_STREAM` | any | the OPL as samples on the YM, 2,410-19,820 Hz | 28% at 8 kHz; takes Timer A and the YM |
| `ADLIB_OUT_MIX` | any | mono signed bytes for the program's mixer, 2,410-25,033 Hz (0 is 12,517) | 4.1% with SBTEST's own mixer at 12,517 Hz |

- **`ADLIB_OUT_MIX` is the one for a game with sampled effects.** An STE
  has one DMA, and music that takes it leaves no room for them. The
  program's mixer calls `adlib_read(dst, frames)` every time it mixes,
  even while the music is muted. The reads pace the music: stop reading
  and it waits rather than skips. `adlib_read` returns how many frames
  were the OPL's, and the rest are silence. Add its bytes in as one more
  voice.
- **Keep the mixer's chunk small.** The resident buffers up to about
  82 ms (the largest power of 2 no more than hz/12 bytes). A mixer that
  takes more at once needs a FIFO of its own, filled from the VBL. That
  adds latency: SDLPoP's ring takes 2,048 frames at a time, and its FIFO
  costs about 0.4 s.
- **Start on the DMA, move to the mix.** A program can open on the DMA
  and move into its mixer once that runs. The hook stops its own DMA
  only if it is still playing the hook's buffer.
- **The stream takes Timer A.** A program that uses Timer A can't use
  the stream. It leaves Timer D, so the serial port keeps working. It
  reads the cartridge at every sample, so on a Mega STE with its cache
  on it plays stale samples. AUTO picks the DMA there.
- **The YM belongs to the OPL** while the notes or the stream play. A
  program's own YM writes below IPL 6 can have their register select
  changed under them.

## Loudness

- **FM can come out quiet against sampled effects at full volume.**
  OpenTyrian and Chocolate Doom raise the output operators' total level
  by 8 steps (6 dB) as they write them.
- **The output operators** are the carrier, and the modulator too on an
  additive channel (register `$C0` bit 0). So track `$C0`.
  `src/atari/opl_atari.c` in Chocolate Doom does it completely.
- **Leave level `$3F` alone.** It means silent, and boosting it makes a
  silenced operator sound. Both ports had this bug at first.
- **Boost only at the write.** Keep the level the engine wrote in its
  own state, for its volume arithmetic.
- **`STDL_OplVolume` stops at 64**, a full voice. Louder needs the boost.
- **`adlib_read` and `STDL_OplRead` are unscaled.** Scale in the
  program's mixer if it needs to. The RP squashes a loud mix through a
  soft knee rather than clipping it.

## General MIDI

For a PC game that sent General MIDI to a Sound Blaster's MPU-401. The
RP plays it on the OPL3, as a Sound Blaster's FM chip played it:

- DMX's voice allocation, as Doom 1.9 used it, with 18 voices.
- Freedoom's GENMIDI bank.
- Drums on channel 10, keys 35-81.

1. **Check `adlib_has_midi()`** after `adlib_init()`: version 3 and
   `BLASTER_FLAG_MIDI`.
2. **Open as for the OPL**, and time with `adlib_delay_us` as above.
3. **`midi_write(b)` for each byte** the driver would have sent the
   MPU's data port. Bytes sent while closed are dropped.
4. **Or port I/O, in UART mode**: `mpu401_outb`/`mpu401_inb` on
   `$330`/`$331`. Every command is acknowledged (`$FE`) and the status
   always says ready, so detection passes. Intelligent mode is not
   emulated. Beside an AdLib's ports:

   ```c
   #define outp(port, val) ((((port) & ~1) == 0x330) ? \
       mpu401_outb(port, val) : adlib_outb(port, val))
   ```

- **What it plays:** note on and off, program change, volume (7), pan
  (10), all sound or notes off (120, 123), reset controllers (121), and
  the pitch bend's top byte. Running status is fine, real-time bytes are
  ignored and SysEx is skipped. Sustain, modulation and expression are
  ignored.
- **MIDI and the OPL share the chip**: a program uses one or the other.
- **A game with OPL instruments of its own** sounds more like itself
  driving the OPL than through General MIDI. TTDOOM plays Doom's MUS
  through the WAD's own GENMIDI lump with `adlib_write`.
- What has been heard on hardware is in `AGENTS.md`, "MD/SideBlaster
  MIDI".

## Levels for visualisers

`adlib_levels()` points at a `struct blaster_levels` in RAM (`blaster.h`):

- `seq` moves with each record, every 20 ms.
- `level` is the whole mix, and `beat` is the bass's jump over its recent
  average.
- `band[4]` holds bass, low mid, high mid and treble.
- `chan[18]` holds each channel's carrier envelope.
- All are 0-255 in 3/8 dB steps.

Each record matches what is being heard, latency included. Measure the
ranges from the program's own music before mapping them: Orb's
`ORBLV.PRG` (`examples/opl3demo`, built with `-DLEVELS`) prints them.

## Xpad

MD/SideBlaster also publishes up to four Bluetooth pads, with rumble,
as an Xpad block. The first pad is also joystick 1, so a program that
reads only the joystick works without Xpad code.

- **For analogue sticks, more buttons, four players or rumble**, read
  Xpad: the Xpad skill, `.claude/skills/xpad/SKILL.md` in atarist-xpad
  (<https://github.com/neilrackett/atarist-xpad>), and its `src/xpad.h`.
- **STDL reads Xpad pads itself**, through `STDL_GetJoystickState` and
  `STDL_HasPad`. See the STDL skill's joystick rows.
- The pads and the music share the resident's hook, so the chaining rule
  above applies to both.

## Testing in EmuMD

EmuMD (<https://neilrackett.com/atarist/emumd>, submodule `emu/emumd`
here) runs MD/SideBlaster's real firmware in Hatari, OPL and pads
included. From this checkout:

```sh
emu/emumd/tools/mdfw build
emu/emumd/tools/mdfw run --headless --no-user-config --frames 3000 \
    --harddrive /path/to/game --record "$PWD/build/run.avi" \
    -O pads=$PWD/emu/pads.txt -- \
    --fast-forward off --conout 2 --auto 'C:\GAME.TOS'
ffmpeg -loglevel error -y -i build/run.avi -vn -ac 2 build/run.wav
```

- **`emu/pads.txt` connects a pad**, so the terminal counts down and
  leaves for the desktop by itself. Without it, the terminal waits for a
  key. The format is in `emu/test/pads.txt`.
- **`--harddrive DIR` is drive C:** beside the firmware, and needs TOS
  1.04 or later. Large programs fit there that a floppy can't hold.
- **Choose the machine.**
  - The default is an STE under EmuTOS. `--machine st`, `megaste` or
    `tt`, and `--tos IMAGE`, go before the `--`.
  - A TT also needs, after the `--`: `--mmu off --monitor vga
    --memsize 2 --ttram 4 --addr24 off`.
  - A plain ST shows what `adlib_open()` does without DMA: the notes.
- **`--fast-forward off` for anything timed.** `--headless` turns
  fast-forward on, and then the RP's core falls behind emulated time, so
  writes go late.
- **Check the WAV, not the frame count.**
  - A held note's pitch, from an FFT.
  - Each write's time, against the program's own schedule.
  - The left/right balance.
  - That nothing is left playing at the desktop.

  The AVI's frames are labelled 50 fps but are the machine's VBLs (60.33
  Hz on a TT's VGA).
- **Add `-V` by hand** for the RP's debug lines, `sound: closed`
  included (a dropped stream). Not in a scripted check: they land in the
  middle of the ST's console lines.
- **Check the cartridge first.** `make emu-sbtest` runs SBTEST, every
  call and output, and checks its recording. If that passes and the
  program doesn't, the fault is in the port.

On hardware, the release's UF2 and `OPL3DEMO.TOS` (Orb) are on the
md-sideblaster release page. `AGENTS.md`'s "Checking MD/SideBlaster on
hardware" is the cartridge's own check.

## Ports to copy from

| Program | Route | What to look at |
| --- | --- | --- |
| Omnispeak (Commander Keen), atarist-omnispeak | STDL | `src/id_sd_stdl.c`: IMF writes, a delay a tick from the game's PIT rate |
| Simon the Sorcerer, atarist-simon | STDL, own mix | `src/sys_sound.c`: `STDL_OplOwnMix(12517)` and `STDL_OplRead` into its ring, under speech |
| OpenTyrian, atarist-opentyrian | STDL | `src/atari/sound_atari.c`: the LDS player, the remainder, a carrier boost |
| Chocolate Doom, Heretic, Hexen, Strife; atarist-chocolatedoom | STDL | `src/atari/opl_atari.c`: an OPL driver, the boost with `$C0` |
| SDLPoP (TT, Falcon), ataritt-sdlpop | STDL SDL2 add-on, own mix | `src/midi.c`: a FIFO for a big mixer, `opl_silence` |
| TTDOOM, ataritt-ttdoom | adlib.h, `ADLIB_OUT_MIX` | `src/atari_opl.c`: a GENMIDI player off MUS events, into the effects' mixer |
| Orb, `examples/opl3demo` here | adlib.h | `src/player.c`, and the levels driving the picture |
| SBTEST, SBYM, `target/atarist/blaster/test` here | adlib.h | every call and output, MIDI and the MPU-401 shim included |

All are on <https://github.com/neilrackett/>.

## Where the detail is

- **`target/atarist/blaster/src/adlib.h`**: the porting guide, in its
  opening comment.
- **`target/atarist/blaster/src/blaster.h`**: the ABI, each output's
  notes, and the levels.
- **`AGENTS.md`**, "MD/SideBlaster OPL3" and "MD/SideBlaster MIDI": how
  it works inside, what it costs, and what has been verified where.
- **STDL** (<https://github.com/neilrackett/atarist-stdl>):
  - `include/stdl/stdl_opl.h`;
  - the stdl skill, `.claude/skills/stdl/SKILL.md`: its sound section,
    and the v1.42.0 notes;
  - for SDL2 programs on a TT or Falcon, the stdl-sdl2 skill.
- **Xpad** (<https://github.com/neilrackett/atarist-xpad>): the xpad
  skill, `.claude/skills/xpad/SKILL.md`, and `src/xpad.h`.
