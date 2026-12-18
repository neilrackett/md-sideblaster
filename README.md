# MD/SideBlaster

Microfirmware for the [SidecarTridge Multi-device](https://sidecartridge.com) by [Neil Rackett](https://x.com/neilrackett)

## Introduction

<img src="./desc/hero.webp" width="640" height="400" alt="MD/SideBlaster: An OPL3 in your SidecarT" />

MD/SideBlaster (formerly MD/Sidepad) enables your SidecarTridge Multi-device to connect up to four Bluetooth gamepads and play OPL3 music on your Atari ST.

It supports almost all Bluetooth gamepads (Xbox One/Series, DualShock, DualSense, Switch Pro, 8BitDo, and more). You can use the first as a joystick and/or mouse, and all four work in any game that supports [Xpad](#xpad), rumble included.

Once installed, simply pair your controller, press M if you'd like to use the right analogue stick as a mouse, then press ESC and you're ready to play - you can leave your existing joystick and mouse connected, MD/SideBlaster works alongside them. More controllers can join whenever they're put into pairing mode, even once you're at the desktop, and R forgets them all so you can start again.

MD/SideBlaster uses the ETV hook by default, as it's more likely to work with games, but you can switch to VBL by pressing H. Both VBL and ETV work with GEM and TOS apps.

To see MD/SideBlaster working, you can download [my Atari ST games](https://neilrackett.com/atarist) or try [the Xpad demo games](https://neilrackett.com/atarist/atarist-xpad), which use every pad with its analogue sticks and rumble.

To hear OPL3 in action, download `OPL3DEMO.TOS`.

Programs can send it General MIDI too, as PC games did to a Sound Blaster's MPU-401, and it plays the music on the OPL3 with [Freedoom](https://freedoom.github.io)'s instruments.

## Installation

1. Download the latest files from the [releases page](https://neilrackett.com/atarist/md-sideblaster).
2. Copy the `.uf2` and `.json` files to the `/apps` folder of your SidecarT's microSD card.
3. On the Booster screen, press ESC for the app list and select the MD/SideBlaster app.
4. To return to Booster, power on and press X when the menu appears.

## Xpad

MD/SideBlaster publishes your controllers as an
[Xpad](https://neilrackett.com/atarist/atarist-xpad) block: a shared
state block, found through the cookie jar, carrying every button, stick
and trigger rather than the four directions and one fire button a
joystick can express. Software written for Xpad therefore gets the whole
pad, analogue sticks and all.

There's room for four pads. Each controller takes the first free one
when it connects and keeps it for as long as it stays connected, and
pads that have player lights show their number. Pad 1 is also your
joystick and mouse; pads 2 to 4 are Xpad only.

Games can make the pads rumble, too. A game sets how hard each motor
should run and that's held until it changes it, but if the game stops
asking, or your ST is reset mid-rumble, the motors stop by themselves
within about a second. Pads without motors simply ignore it.

It runs alongside everything above rather than replacing it, and is
unaffected by the joystick, mouse and hook settings: those change what gets
injected, never what Xpad reports. Nothing needs enabling.

Xpad is a specification rather than a feature of this product, so
anything can publish a block and anything can read one. MD/SideBlaster is
one provider among others.

The specification lives in the `xpad` submodule rather than as a copy
in this tree, so the layout this writes cannot drift from what
consumers are compiled against. Clone with `--recursive`, and update it
deliberately:

    git submodule update --remote xpad

Only one provider may own the cookie at a time, so MD/SideBlaster and
another provider such as COMpad are alternatives rather than something
to run together.

## Adding it to your own software

Your own games and apps can use MD/SideBlaster's OPL3, MIDI and Xpad
controllers. Programs built on [STDL](https://neilrackett.com/atarist/atarist-stdl)
need only a few calls. Any other program can include
[`adlib.h`](target/atarist/blaster/src/adlib.h): the comment at the top
is the porting guide.

This repo also includes a skill for coding agents,
[`.claude/skills/sideblaster`](.claude/skills/sideblaster/SKILL.md),
which takes them through both routes and testing in EmuMD, and points
them to the Xpad skill for controllers. To use it, paste something like
this into your agent:

```text
Take a look at https://github.com/neilrackett/md-sideblaster and read its
sideblaster skill, then add MD/SideBlaster support to my game: its music
on the OPL3, and Xpad controllers with rumble.
```

## Running it on your computer

You can run MD/SideBlaster in [Hatari](https://www.hatari-emu.org) on your Mac or PC with [EmuMD](https://neilrackett.com/atarist/emumd), no Multi-device needed. There's no Bluetooth there, so the controllers are played from a script instead: `emu/pads.txt` connects three, and `make emu PADS=myscript.txt` plays your own.

    make emu        # the firmware in Hatari, with scripted controllers
    make emu-test   # boots it headless, then checks four slots and rumble from the ST

`make emu-test` needs [atarist-toolkit-docker](https://github.com/sidecartridge/atarist-toolkit-docker) for the ST test program and mtools for its floppy. Add `EMUMD=path/to/emumd` to use an EmuMD checkout other than the `emu/emumd` submodule.

## Known limitations

- MD/SideBlaster talks to your Atari ST through the system `joyvec`, so games and demos that read the IKBD ACIA interrupt directly, rather than going through `joyvec`, won't see your controller as a joystick. Software that reads Xpad is unaffected, because it reads the pads from memory instead.
- That memory is kept up to date by the same resident handler, on the VBL or, in ETV mode, the system timer. A game that takes over that interrupt without passing it on would see Xpad pads stop responding too; switching modes with `H` gets round it. Flashback, and anything else built on STDL, passes both on.
- Rumble needs a controller Bluepad32 can drive the motors of: Xbox One/Series, DualShock 3 and 4, DualSense, Switch Pro and Joy-Cons, among others. 8BitDo and generic pads have none.
- Development has focussed on Xbox One/Series gamepads, so if you have a different controller, please let us know how you get on.

## What's next?

We've had a lots of other ideas (although that doesn't mean we'll implement them all), like:

- Can we inject IKBD ACIA interrupt directly to support more games?
- Map buttons to keys?
- Support Bluetooth mice?
- Support Bluetooth keyboard?

Think you can help? Got an idea of your own? We'd love to hear from you, so why not let me know on [X](https://x.com/neilrackett) or submit a PR.

## License

The source code of the project is licensed under the GNU General Public License v3.0. The full license is accessible in the [LICENSE](LICENSE) file.

The exceptions are the two headers a program uses to reach MD/SideBlaster's OPL3, [`blaster.h`](target/atarist/blaster/src/blaster.h) and [`adlib.h`](target/atarist/blaster/src/adlib.h), which are under the BSD 2-clause licence written out in each, so a program of any licence can include them.

The General MIDI instruments, [`genmidi.h`](rp/src/include/genmidi.h), are Freedoom's, used under its licence:

<details>
<summary>Freedoom's licence</summary>

    Copyright (c) 2001-2024 Contributors to the Freedoom project.
    All rights reserved.

    Redistribution and use in source and binary forms, with or without
    modification, are permitted provided that the following conditions are
    met:

     * Redistributions of source code must retain the above copyright
       notice, this list of conditions and the following disclaimer.
     * Redistributions in binary form must reproduce the above copyright
       notice, this list of conditions and the following disclaimer in the
       documentation and/or other materials provided with the distribution.
     * Neither the name of the Freedoom project nor the names of its
       contributors may be used to endorse or promote products derived from
       this software without specific prior written permission.

    THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS
    IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
    TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
    PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER
    OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
    EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
    PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
    PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
    LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
    NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
    SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

</details>
