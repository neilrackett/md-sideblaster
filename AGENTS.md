# AGENTS.md — MD/SideBlaster

Guidance for any agent (Claude Code, etc.) working in this repo. `CLAUDE.md` just imports this file.

See also: `programming.md` (full shared-region table and budget rules), `README.md` (high-level region/userfw overview), and the sibling apps `md-drives-emulator`, `md-snap`, `md-devops`, `md-js` in the same parent folder — they are proven references for the cartridge/handoff patterns and were leaned on heavily while debugging.

## What this repo is

Template-derived **Sidecartridge Multi-device microfirmware app** targeting Atari ST / STE / MegaST(E). Each "app" is a UF2 image that runs on a Raspberry Pi Pico (RP2040) plugged into the Multi-device cartridge slot, emulating a ROM cartridge for the Atari while also handling networking, SD card I/O, and config. Public build/usage docs: <https://docs.sidecartridge.com/sidecartridge-multidevice/programming/>.

**MD/SideBlaster** pairs up to four Bluetooth gamepads with the Atari ST, injects the first as **joystick 1** (optionally right-stick-as-mouse) and publishes all four, with rumble, as an Xpad block. The BLE host is Bluepad32 on the Pico W's CYW43 chip; WiFi is stripped because it shares that chip. UUID `7795c766-c5a8-4607-bc7d-01c55e03d300`; **`pico_w`-only** (CYW43 required for BLE).

## Environment setup

- **ARM GNU Toolchain** — export `PICO_TOOLCHAIN_PATH` to its `arm-none-eabi/bin` dir. The project historically pins **14.2**; the current dev box uses **15.2** (`/Applications/ArmGNUToolchain/15.2.rel1/arm-none-eabi/bin`) and it builds and runs cleanly. Both work — the last toolchain-sensitive serving bug was removed by the inline hook-publish fix (see the ETV serving lesson below). If you see `arm-none-eabi-gcc not found`, this var is wrong.
- **`atarist-toolkit-docker`** (`stcmd`) — needed for the m68k target. `stcmd` requires a PTY (`pty=true`). `target/atarist/build.sh` exports `STCMD_NO_TTY=1` for every stcmd call it makes; export it yourself only if invoking `stcmd` directly from a non-TTY context (CI, sub-shells).
- **Raspberry Pi Debug Probe / Picoprobe** for the serial console — TX, RX, and **both** GND pins must be connected. The debug UART is the main "verification" channel; the one host test is `make -C rp/test test`.
- **SDK paths** — auto-set from the repo if unset; to set explicitly:
  ```bash
  export PICO_SDK_PATH=$REPO_ROOT/pico-sdk
  export PICO_EXTRAS_PATH=$REPO_ROOT/pico-extras
  export FATFS_SDK_PATH=$REPO_ROOT/fatfs-sdk
  ```
- Optional debugger helpers: `export ARM_GDB_PATH=…/arm-none-eabi/bin`, `export PICO_OPENOCD_PATH=…/openocd/tcl`.

## Build

Top-level build is driven by `build.sh` in the repo root:

```bash
# <board_type> = pico | pico_w | sidecartos_16mb   (MD/SideBlaster is pico_w only)
# <build_type> = debug | release   (note: always compiled as MinSizeRel — see below)
# <app_uuid_key> = UUID4 identifying this app, must match desc/app.json
./build.sh pico_w release 7795c766-c5a8-4607-bc7d-01c55e03d300
```

Build flow (orchestrated by `build.sh`):
1. Increments the patch version (`tools/bump_version.sh`) and copies `version.txt` into `rp/` and `target/atarist/`.
2. Builds the Atari ST target (`target/atarist/build.sh`) via `stcmd make`. Enforces an **8 KB hard limit** on `BOOT.BIN` (`CHANDLER_CARTRIDGE_CODE_SIZE` in `rp/src/include/chandler.h`, mirrored as `CARTRIDGE_CODE_SIZE` in `target/atarist/src/main.s`); over-budget aborts with `ERROR: cartridge code is N bytes; limit is 8192`. A separate copy (`FIRMWARE.IMG`) is padded to 64 KB to fill the shared region, and `firmware.py` converts it into `rp/src/include/target_firmware.h` (a C byte array embedded in the RP firmware).
3. Builds the RP firmware (`rp/build.sh`): pins submodule versions (pico-sdk 2.2.0, pico-extras sdk-2.2.0, fatfs-sdk at a specific commit), runs CMake, produces `rp/dist/rp-<board>.uf2`. FatFs config lives at `rp/src/ff/ffconf.h` and shadows the submodule's default via `target_include_directories(... BEFORE PRIVATE)` in `rp/src/CMakeLists.txt`, so the `fatfs-sdk` submodule stays pristine.
4. Computes MD5, renames to `dist/<APP_UUID>-<VERSION>.uf2`, and substitutes UUID/MD5/version into `dist/<APP_UUID>.json` from the `desc/app.json` template.

Successful builds drop UF2s into `dist/` and print the MD5 used in the generated JSON manifest. Verification = `make -C rp/test test` passes (the Xpad block writer's and the rumble decisions' host tests, also run by CI), the build succeeds, the UF2 boots on hardware, and behaviour is confirmed over the serial console.

### Build gotchas
- **CMake always builds with `-DCMAKE_BUILD_TYPE=MinSizeRel`** regardless of `<build_type>`. A full `Release` previously caused breakage (memory/over-optimization); the legacy line is left commented in `rp/build.sh`. `<build_type>` only controls the `DEBUG_MODE` macro and the dist filename.
- **`DEBUG_MODE` → `_DEBUG` in CMake:** `debug` builds keep `DPRINTF` (UART on); `release` compiles them out (silent). This was **broken** for a long time: `rp/src/CMakeLists.txt` had `if (NOT _DEBUG) set(_DEBUG 1)`, and CMake treats the string `"0"` as false, so `release` (DEBUG_MODE=0) was forced back to `_DEBUG=1` — **every** build shipped full UART logging. Fixed to `if (NOT DEFINED _DEBUG OR "${_DEBUG}" STREQUAL "")`. If a release build is ever chatty on UART again, look here first.
- **`firmware.py` odd-length trap:** it trims trailing zeros from the 64 KB image, then aborts with `ValueError` if the result is an **odd** number of bytes. `target/atarist/build.sh` now checks its exit code and fails hard (`exit 6`); before that, a failed run left the previous `rp/src/include/target_firmware.h` in place and the RP build silently embedded a **stale** cartridge → ST boots straight to desktop, no terminal. If you append `dc.b` data to the m68k image and hit this, pad `userfw.s` so the trimmed size stays even (a trailing `dc.w $FFFF` outside the copied block works — see the ETV `userfw.s`).
- `CHARACTER_GAP_MS` must remain defined (700) in `rp/src/include/blink.h` — removing it breaks the RP build.
- Harmless VASM warnings during the m68k build (`target data type overflow`, `trailing garbage after option -D`) can be ignored.
- `stcmd` without a PTY fails with `the input device is not a TTY`; without `STCMD_NO_TTY=1` the m68k build can fail **silently**, the previous `BOOT.BIN` survives, and the RP firmware serves a stale cartridge → garbage on the ST while commands still work. Confirm `target/atarist/dist/BOOT.BIN` was regenerated by the current build (compare timestamps in `dist/`).
- **A failed RP compile still produces a UF2.** `rp/build.sh` copies `rp/build/rp.uf2` whatever the compile did, so the root `build.sh` checksums and renames the *previous* one. Check that file's timestamp, or scroll back to the first error.
- **Run `target/atarist/build.sh` from `target/atarist`** (`cd target/atarist && STCMD_NO_TTY=1 ./build.sh $PWD all` rebuilds just the cartridge and `target_firmware.h`). From the root, `firmware.py` can't find its file.
- `SKIP_VERSION_BUMP=1 ./build.sh pico_w debug <uuid>` builds without bumping `version.txt`, for test builds.

### CI / release
- `.github/workflows/pr.yml` runs `make -C rp/test test`, `make -C target/atarist/blaster/test test` and then `make` on every pull request into `main`: the host tests and a build check, nothing else. The tests go first because they need only a C compiler, so a broken block layout fails in seconds rather than after both toolchains have installed. It has a read-only token and no `APP_UUID_KEY`, so the Makefile falls back to the sample UUID and the job still works for PRs from forks.
- `.github/workflows/release.yml` runs on every push to `main` (so a merge releases) and can also be dispatched by hand, refusing to run off `main` either way. It runs `make`, tags `version.txt`, force-moves the lightweight `latest` tag, and replaces the UF2, the JSON and `OPL3DEMO.TOS` on the standing "latest" release with `gh release upload --clobber`. That is a rolling release: the release's title and body are never touched, so they stay hand-written.
- **The toolkit image** (`logronoide/atarist-toolkit-docker-x86_64`) is only on Docker Hub, which sometimes rate-limits anonymous pulls from GitHub's runners: a 429 from `auth.docker.io/token`, after which the installer carries on without the image and the build fails on `stcmd`. v2.1.0's release failed four times on it. Re-run the workflow later. `mirror.gcr.io` has the image's index but not its layers, so it fails the same way. Logging in to Docker Hub with a token, as a repository secret, would take the runner out of the anonymous limit.
- **Merging to `main` publishes.** Bump `version.txt` in the branch if the merge should carry a new version number; merging without a bump re-releases under the existing tag, which is left where it is, and only moves `latest`. Doc-only merges rebuild and republish too.
- The app UUID comes from the `APP_UUID_KEY` repository secret; `uuid.txt` is deliberately not committed, and the workflow fails on its first step if the secret is missing rather than quietly building under the sample UUID.
- `make tag` tags HEAD with the contents of `version.txt` and pushes the tag. It triggers nothing: only a push to `main` releases, and a tag push is not one. The release workflow does its own tagging anyway, so this is now just a manual convenience.
- `upload_s3.sh <file>` is a manual one-off uploader; needs `AWS_ACCESS_KEY_ID` / `AWS_SECRET_ACCESS_KEY`.

## Architecture

Two-target build: m68k assembly runs on the Atari ST, is compiled into a ROM image, embedded as a C array inside the RP2040 firmware, and served back to the Atari over the cartridge bus that the RP2040 emulates via PIO + DMA.

### Atari ST side (`target/atarist/`)
- `src/main.s` — m68k cartridge boot + dispatch + terminal. Lives at `$FA0000` (ROM4 cartridge region). Defines the cartridge header (`CA_MAGIC`, `CA_INIT`, …), command magic numbers, and the shared-variable layout.
- `src/userfw.s` — **the primary extension point for app-specific m68k code.** `src/userfw.ld` places `main.s` at offset `0x0000` (2 KB budget) and `userfw.s` at `0x0800` (6 KB budget); `main.s` exposes the latter as `USERFW equ (ROM4_ADDR + $800)`. When the RP raises `CMD_START = 4` on the cartridge sentinel, the m68k's vsync-polled `check_commands` dispatches to `rom_function`, which `jmp`s to `USERFW`.
- Adding more m68k modules: add a `.text_<name>` section in `userfw.ld`, mirror the offset with an `equ (ROM4_ADDR + $????)` in `main.s`, and add the `.o` target to `target/atarist/Makefile` (like `gemdrive.ld` in `md-drives-emulator`).
- The cartridge image (header + all `.text_*` sections) must fit in 8 KB; a 64 KB padded copy becomes `target_firmware.h`.

### Shared 64 KB cartridge region
The Atari sees a 64 KB window `$FA0000`–`$FAFFFF`, mirrored RP-side at **`0x20030000`** (the `ROM_IN_RAM` base). **Single source of truth** for cross-target layout — both sides derive every offset symbolically from `rp/src/include/chandler.h` (RP) and `target/atarist/src/main.s` (m68k). **Never hard-code an address inside this region.**

| Offset | Symbol | Size | Purpose |
| --- | --- | --- | --- |
| `$FA0000` | cartridge image | 8 KB | m68k header + all `.text_*` sections (hard limit) |
| `$FA2000` | `CMD_MAGIC_SENTINEL` | 4 B | m68k polls here for NOP/RESET/BOOT_GEM/START/TERMINAL words |
| `$FA2010` | 60 × 4 B indexed shared variables (`SHARED_VARIABLES`) | 240 B | after `RANDOM_TOKEN`/`SEED`/reserved at `$FA2004`–`$FA200F` |
| `$FA2100` | `APP_BUFFERS` / `APP_FREE` | ~40 KB | app arena (first 512 B reserved, once the high-res mask table) |
| `$FAC180` | `FRAMEBUFFER` | 16000 B | 640×200 mono; at the top so an overrun walks off the 64 KB end |

See `programming.md` for the full table and budget rules.

### RP2040 side (`rp/src/`)
- `main.c` — sets clock/voltage, single-sample SELECT-at-boot → Booster hatch, `gconfig_init` (global) then `aconfig_init` (per-app), hands off to `emul_start()`. Config-init failure jumps to Booster via `reset_jump_to_booster()`. **Don't add features to `main.c`** — put them in `emul.c`. (Early-boot recovery hatches like the SELECT check are the deliberate exception; keep them single-sample, no loops/delays.)
- `emul.c` / `emul.h` — the app's main loop and entry point; add features here.
- `romemul.c` / `romemul.pio` — PIO + chained-DMA runtime that serves the cartridge ROM bus autonomously (no CPU/IRQ). The serving base is `&__rom_in_ram_start__ >> 16` pushed to the PIO once; `__rom_in_ram_start__` **must** be 64 KB-aligned (it is, at `0x20030000`).
- `commemul.c` — ROM3 command-receive channel (m68k→RP). Needs `commemul_init()` once at startup (in `emul_start()` after `chandler_init()`). No `Keystroke:` logs → check this first. commemul + romemul share **pio0**; commemul's ring is `__attribute__((aligned(COMM_RING_SIZE_BYTES)))`.
- `gconfig.c` / `aconfig.c` — global vs per-app config in dedicated flash sectors, on top of `settings/`.
- `network.c`, `httpc/`, `download.c` — Wi-Fi/BLE (CYW43, lwIP poll mode), HTTP client, firmware download.
- `sdcard.c`, `hw_config.c` — FatFs over SPI/SDIO.
- `display.c`, `display_term.c`, `term.c`, `u8g2/` — terminal rendered into the Atari framebuffer and/or a local OLED.
- `blink.c`, `select.c`, `reset.c`, `tprotocol.c`, `chandler.c` — LED Morse status, SELECT button, soft reset/jump-to-booster, transport primitives, command handler + shared-var access.

### Memory layout (`rp/src/memmap_rp.ld`)
The RP2040's 2 MB flash and 264 KB SRAM are sliced into named regions; code must not stomp on them.

| Region | Origin | Length | Purpose |
| --- | --- | --- | --- |
| `FLASH` | `0x10000000` | 1024 K | App code |
| `ROM_TEMP` | `0x10100000` | 128 K | Scratch for loaded ROMs |
| `BOOSTER_APP_FLASH` | `0x10120000` | 768 K | Reserved for Booster (do not write) |
| `CONFIG_FLASH` | `0x101E0000` | 120 K | 30 sectors of per-app config |
| `GLOBAL_LOOKUP_FLASH` | `0x101FE000` | 4 K | UUID → config-sector lookup |
| `GLOBAL_CONFIG_FLASH` | `0x101FF000` | 4 K | Global config |
| `RAM` | `0x20000000` | **192 K** | .data/.bss/heap (reclaims the old upper 64 KB) |
| `ROM_IN_RAM` | **`0x20030000`** | **64 K** | cartridge mirror served to the Atari (**not** `0x20020000` — older docs were wrong) |
| `SCRATCH_X` / `SCRATCH_Y` | `0x20040000` / `0x20041000` | 4 K each | core1 / core0 stacks |

Core 0 owns flash writes (`PICO_FLASH_ASSUME_CORE0_SAFE=1`) and overclocks to 225 MHz at `VREG_VOLTAGE_1_10`. **Caveat:** `__StackLimit` (the heap ceiling) is computed as `ORIGIN(RAM)+LENGTH(RAM)+LENGTH(ROM_IN_RAM)` = `0x20040000`, i.e. the heap is *allowed* to grow through the cartridge mirror. Same as md-snap; md-devops caps it at `ORIGIN(RAM)+LENGTH(RAM)`. It was investigated and ruled out as the cause of the ETV debug-serving bug, but it's a latent fragility if heap use ever gets heavy.

### App identity
`CURRENT_APP_UUID_KEY` (from `APP_UUID_KEY` at CMake time) must match `uuid` in `desc/app.json` and keys into `GLOBAL_LOOKUP_FLASH` to find this app's config sector. Mismatch → jump to Booster.

## Xpad

`xpad` is a **submodule** at the repository root, not a vendored copy:
`rp/src/xpadstate.c` writes that ABI and must not drift from what
consumers are compiled against. Do not edit anything under `xpad/`;
change it upstream in atarist-xpad and bump.

    git submodule update --remote xpad

Two things it is worth knowing before changing anything here.

`xpadstate.c` carries `_Static_assert`s tying its own offsets to the
header, so a bump that moves a field fails the build rather than
producing a block nobody agrees with. Keep them. Two of them guard
`userfw.s` too: `OFF_REQ == 22` (its `XPAD_REQ_PTR_ADDR`) and the
`XPAD_REQ` layout (its hand-laid `res_req`).

`target/atarist/src/userfw.s` includes xpad's generated `xpad.inc`
directly. That works because `target/atarist/build.sh` mounts the
repository root (`stcmd` mounts exactly one directory) and runs make in
the subdirectory, with `-I../../xpad/src` in the Makefile; build.sh
refuses with a clear message if the submodule is missing. The one Xpad
number still spelled out by hand is `XPAD_BLOCK equ $FA2300`, the
block's home in the cartridge window, which is this product's choice
rather than xpad's and is pinned on the RP side by a `_Static_assert`
against `CHANDLER_APP_FREE_OFFSET`. `XPAD_REQ_PTR_ADDR` is derived from
it and `XPAD_HDR_FIXED`, because `xpad.inc` deliberately stops before
the pointer fields, as are the `XB_` equates `userfw.s` copies the
block by. `xpadstate.c` asserts their sizes (122 bytes, four pads, a
32-byte name).

### Xpad is read from RAM, never from the window
The RP still publishes the block at `$FA2300`, but **the cookie points
at `res_block`, a copy in the resident's RAM**. `mirror_block` makes it
in the installer, after the handshake: the header, both buffers and the
provider name (into `res_provider`), with `req` set to `res_req` and
`XPAD_CAP_RUMBLE` set only if the handshake confirmed it (`RQ_ON`).
`do_xpad`, on every hook tick, copies the RP's front buffer into the
copy's back buffer whenever the RP's `seq` has moved, rechecks the RP's
`seq` and `active`, then commits `seq` before `active`, as any provider
must. A Malloc failure still publishes the window itself.
- **Why:** with consumers reading the window directly, Flashback
  (atarist-reminiscence r26, STDL) froze silently on hardware whenever a
  cutscene was skipped with the pad. It happened with four pads and in an
  older single-pad release, under VBL and ETV, at 8 MHz with no cache, and with `J` and
  `M` off. Never in Hatari/EmuMD, never with COMpad (whose block is in
  RAM), never when skipping with the keyboard. The mechanism was never
  found; the RAM copy fixed it on hardware. **Don't point the cookie
  back at the window** to save the copy.
- **The trade-off:** Xpad now depends on the hook running, as the
  joystick and mouse always did. A game that takes `$70` (VBL mode) or
  Timer C (ETV mode) without chaining freezes the pads. STDL chains both.
- The copy is 48 bytes, made at most once per RP commit (every 20 ms).

## MD/SideBlaster specifics

The pieces below are hard-won and non-obvious — read before touching the command path, joystick injection, or the booster/desktop exits.

### Keymap (single-key, `sidepadInputCb`)
`ESC` = exit to GEM desktop (installs the joystick hook on the way out), `R` = reset: disconnect every pad and forget every bond (new pads can pair at any time without it; it was `P` for Pair before pairing became always open), `M` = toggle right-stick-as-mouse, `J` = toggle joystick injection, `X` = toggle Xpad (block + cookie), **`H` = toggle VBL (`$70`) / ETV (`$400`) hook mode**, `B` = exit to Booster (full chip reset). The dedicated ST **Help** key toggles a help screen; it carries no useful ASCII, so `sidepadInputCb` dispatches it from the scan code (`SCAN_HELP = 0x62`) in bits 16–23 of the keystroke payload (`TERM_KEYBOARD_SCAN_MASK`). The template terminal is **line-based** (`term_command_cb` buffers until Enter), so MD/SideBlaster registers its **own** `chandler_addCB(sidepadInputCb)` to act on the first keypress. `APP_TERMINAL_START` = ESC, `APP_TERMINAL_KEYSTROKE` = any other key. `H`/`M`/`J`/`X` persist via per-app config (`ACONFIG_PARAM_HOOK` / `ACONFIG_PARAM_MOUSE` / `ACONFIG_PARAM_JOYSTICK` / `ACONFIG_PARAM_XPAD`; joystick and Xpad default on when the key is absent), saved in `exitToGemDesktop`.

### A resent key is one keypress (`sidepadInputCb`)
`send_sync` resends a command that has not been answered when its timeout runs out (`CMD_RETRIES_COUNT`), and `COMMAND_TIMEOUT` is a **loop count**: about 340 ms on an 8 MHz ST, but about 50 ms on a TT, which is no longer than the app loop's `SLEEP_LOOP_MS`. chandler ignores a resend that arrives while the original is still pending, but it answers only after the callbacks return, and `M`/`J`/`X`/`H` redraw the whole screen inside the callback. A resend landing in that window was read as a new command on the next pass, so **on a TT a toggle flipped and flipped straight back**. `sidepadInputCb` now drops a terminal command whose token is the last one's: a resend reads the same `RANDOM_TOKEN_SEED` as the original, and the answer is what changes it, so a new keypress never matches. Only for `APP_TERMINAL_START`/`APP_TERMINAL_KEYSTROKE`: the resident's Xpad commands all send token 0. Reproduced in EmuMD on `--machine tt` with TOS 3.06 by sleeping 40 ms in the callback (5 presses of `J`, 8 toggles; 5 with the guard; an STE never resends). Anything new and not idempotent that the ST sends with `send_sync` needs the same care.

### Joystick injection (`target/atarist/src/userfw.s`)
- Hook the **VBL autovector `$70`**, *not* a `_vblqueue` slot — GEM reclaims free `_vblqueue` slots when the desktop loads, silently de-linking the hook. `$70` is the OS VBL entry; GEM only adds/removes `_vblqueue` entries (which the `$70` handler walks), so a hook there survives into the desktop. Chain to the saved original.
- **VBL vs ETV (selectable, implemented and hardware-verified):** two resident entry points share one `do_inject` routine and the same `push orig_hook; rts` chain (valid for the `$70` autovector — orig rte's the interrupt frame — **and** the `$400` etv_timer subroutine — orig rts's back to TOS' MFP ISR which rte's; confirmed against `md-devops` runner.s). The installer reads the hook-mode flag from shared-var **slot 6** (`HOOK_FLAG_ADDR = $FA202B`) and hooks `$70` or `resident_etv_start` at `$400`. `etv_timer` is called at **50 Hz** (every fourth tick of the 200 Hz Timer C, not every tick), the same as a PAL VBL, so the ETV entry injects on every call. It used to divide by four again, on the belief that `etv_timer` ran at 200 Hz, which left ETV mode, the default, injecting at 12.5 Hz; measured under TOS 1.62, TOS 2.06 and EmuTOS in Hatari, it is 50 Hz. Don't reintroduce a divider. **Default = ETV** (`ACONFIG_PARAM_HOOK` default `"true"`); `[H]` switches to VBL. ETV survives programs that replace the VBL vector, so it's the more compatible default (esp. games).
- The cartridge region is emulated **read-only**: fetches/reads work, **stores bus-error**. The resident handler keeps writable state (prev sample, packet buffer, saved joyvec, orig hook, rumble state) in RAM — the installer `Malloc`s a block (`GEMDOS_Malloc` 72) and copies a position-independent handler in. Reads of the shared region still work, so it reads the controller byte in place.
- Read **joyvec live each frame** from KBDVECS (`XBIOS Kbdvbase` 34, joyvec at **offset 24** — not 20). A reader typically installs its own joyvec *after* us; a snapshot would bypass it. Same live-read for mousevec (offset 16).
- Synthesise a TOS joystick packet `[$FF, joy0, joy1]` with the `$FF` header at an **odd** address (consumers read `move.w 1(a0)`). Our state → **joy1**. IKBD encoding: bit0=Up, bit1=Down, bit2=Left, bit3=Right, **bit7=Fire**. The RP packs fire into bit6; userfw moves it to bit7.

### The terminal is 640x200 (`display.c`, `term.h`, `main.s`, `emul.c`)
- The framebuffer is 640×200, one bit a pixel, 80 columns of 8×8 text. `main.s` shows it in **medium resolution** on a colour monitor and **high resolution** on a mono one. Medium writes each framebuffer word to both planes (colour 3). High res writes each row twice, and needs no pixel doubling, so the high-res mask table is gone.
- Switching to medium changes TOS's state, so `main.s` saves the resolution and palette colour 3 in its relocated RAM copy (`saved_rez`, `saved_color3`). It sets colour 3 to colour 15's value (low res's foreground). `boot_gem` puts both back before the banner and GEM. `saved_rez` stays -1 on mono, or after a warm reset that skips the terminal, and nothing is restored then.
- A medium-res cell is twice as tall as it is wide, so the visualiser is drawn twice as many cells wide as tall to stay square: an 18×9 box with a 6×3 blob. Anything new in that area should follow suit.
- The full copy is 8000 words through a `rol.w #8` byte swap. That is about 64 ms on an 8 MHz ST, so the terminal redraws at about 15 Hz, which is faster than the RP's 100 ms UI refresh.
- `renderControllerScreen`'s buffers (`currentLines`, `updates`, 4 KB) are **static**: at 80 columns they are about 6 KB, too much for core 0's 4 KB stack. That is safe because a refresh never runs inside another.
- **TT speaker:** on a TT (`_MCH` high word 2) `main.s` switches the internal speaker off while the terminal is shown, and `speaker_restore` puts it back in `boot_gem` and before `.reset`, as the Booster's own screen does (`rp2-booster-bootloader`, `term/atarist/src/main.s`). Setting bit 6 of the YM's port A is off; TOS leaves it clear. It goes through XBIOS `Giaccess`/`Ongibit`/`Offgibit`, only ever touches that bit, and does nothing if TOS already had it off or on a warm reset that skips the terminal (`speaker_was_on` stays clear). Hatari does not emulate the speaker; `--trace psg_write` shows the bit.
- `main.s` uses 2008 of its 2048 bytes (v2.0.0, after the rename to MD/SideBlaster lengthened its banners). `inc/sidecart_functions.s` still carries `detect_hw`, `get_tos_version` and `send_sync_write_command_to_sidecart`, which nothing here calls: several hundred bytes to take back if it runs out.
- `make emu` shows colour; add `-- --monitor mono` to `mdfw run` for mono.

### Multiple pads (`controller.c`, `xpadstate.c`)
- A pad's **slot is its Bluepad32 device index**: the first free one when it connects, kept while it stays connected. `CONFIG_BLUEPAD32_MAX_DEVICES` (`rp/src/bt/sdkconfig.h`), `CONTROLLER_MAX_PADS` and `XPADSTATE_PAD_COUNT` are all 4 and asserted equal. **Slot 0 alone** is joystick 1 and the mouse (`controller_getState()` is slot 0, so the injection, banner, auto-exit and visualiser code reads only it); every slot is an Xpad pad, and `xpadstate_publish()` writes all four every commit so no slot is ever two commits old. `pad_count` is immutable for a published block, so empty slots are there from the start as `XPAD_TYPE_NONE`.
- Pairing is always open: Bluepad32 scans from `on_init_complete` and never stops, so a pad in pairing mode joins whenever a slot is free, desktop included. `R` (Reset) disconnects every slot and deletes all keys.
- On ready, a pad's player LEDs are set to `1 << slot` where the driver has them.
- `X` (Xpad off) stays, deliberately, even though pads 2-4 and rumble only reach games through Xpad: with it off, MD/SideBlaster leaves the cookie alone, so another Xpad provider (COMpad, atarist-xpad's example drivers) can own it. That is how those get tested on an ST with the Multi-device fitted. Don't remove it as redundant.
- `MAX_NR_L2CAP_CHANNELS` is 10, not the 6 Bluepad32's example ships: a Classic HID pad holds two channels, so 6 only fits three Classic pads.
- **RAM:** `g_devices` is ~23 KB for four devices. With the OPL3 as well (below), `.bss` ended at `0x2002b4c4` in v2.0.0, ~19 KB below `ROM_IN_RAM`, and with MIDI at `0x2002b7a4`, ~18 KB below; before the four pads there were ~53 KB. The heap may legally grow into the cartridge mirror (see the `__StackLimit` caveat), so watch heap use.
- **Partly verified risk:** BTstack's link-key TLV defaults to `PICO_FLASH_BANK_STORAGE_OFFSET` = the last 8 KB of flash (`0x101FE000`), which is exactly `GLOBAL_LOOKUP_FLASH` + `GLOBAL_CONFIG_FLASH` in `memmap_rp.ld`. Nothing overrides it. More bonds mean more writes there. On 2026-12-15, with two pads paired on the Mega STE and the TT, the app still booted and the pads reconnected across two power cycles, one after `R` and pairing again. Four pads are untested. If it ever stops booting after pairing, the likely fix is a `PICO_FLASH_BANK_STORAGE_OFFSET` in an unused region, but decide that deliberately.

### Rumble (`userfw.s`, `rumble.h`/`rumble.c`, `emul.c`)
- The **`XPAD_REQ` area is `res_req` in the resident's Malloc'd RAM block**. The installer (if the Xpad flag is set) sends `APP_XPAD_REQ_ADDR` with the address and polls `XPAD_REQ_PTR_ADDR` (`$FA2316`) until the RP has written it back, resending every 8 frames, giving up after ~50 frames (each frame's `_frclock` wait is spin-capped so boot can never hang). That proves the ROM3 path and starts a new rumble session on the RP. Then `mirror_block` copies the block into RAM (see above), the cookie goes in pointing at the copy, then the hook. On a timeout rumble stays off for the session (`RQ_ON` clear, and the copy has no `req` and no `XPAD_CAP_RUMBLE`). Malloc failure: the cookie points at the window, `req` NULL. A warm reset re-Mallocs and handshakes again.
- `xpadstate_setReq()` writes `req`, then claims `XPAD_CAP_RUMBLE`. Rumble is claimed whenever there is a request area, not only while a pad with motors is connected: consumers read caps once, pads hot-plug, and a pad without motors ignores it.
- **ROM3 commands from the resident**, ids clear of the terminal's 0/1, defined in both `emul.c` and `userfw.s`: `APP_XPAD_REQ_ADDR $5850` (payload after the zero token: address low word, high word) and `APP_XPAD_RUMBLE $5851` (four words, `rumble[i][0] << 8 | rumble[i][1]`, i.e. the big-endian words at `req+4`). Same framing and checksum as `send_sync` (`$ABCD`, cmd, size incl. token, words, cmd+size+Σwords), but sent by `res_send` in the resident, fire and forget: it runs in an interrupt, and nothing waits on the token echo. Nothing else issues ROM3 reads after `boot_gem`, so there is nothing to interleave with.
- **State, never events:** chandler holds one pending command and drops a *different* one that arrives meanwhile, so every rumble frame carries all four pads. `do_rumble` sends when `req.seq` moves, at most every 30 ms (`RQ_MIN_GAP`, so two different frames cannot share one 20 ms RP drain), every 200 ms (`RQ_KEEPALIVE`) while any motor is on, and once more after they all go off. Nothing at all until a consumer first bumps `seq`. Both are timed on `_hz_200`, never in hook ticks: the hook's rate depends on VBL/ETV mode and the display, and the RP's timeout is real time. Counting ticks is how the first version tripped its own safety stop under ETV (see below).
- **Safety stop:** the RP re-arms a held level as a 250 ms burst every 200 ms, but only while frames keep arriving: a pad with no frame for 600 ms is stopped once (`rumble_logic_tick`). That is what stops a motor when the ST resets or a game unhooks `$70`/`$400`. COMpad lacked it. `APP_XPAD_REQ_ADDR` also stops everything (a new session), and a disconnect forgets the slot's levels.
- **Both burst loops in `exitToGemDesktop()` call `chandler_loop()`**, because the installer's handshake runs inside the `CMD_START` burst. Don't remove them.
- The decisions are SDK-free in `rumble.h` and host tested by `rp/test/rumble_test.c`.

### RP→m68k handoff (`emul.c` exit path + `main.s`)
- **Inject only on exit-to-desktop, never during the terminal loop.** Installing the hook while the terminal is live races the VBL handler's cartridge-bus reads against the terminal's `send_sync` protocol and corrupts keystroke delivery.
- Exit sequence (`exitToGemDesktop`): publish the hook-mode flag (slot 6) **inline** first, then send `DISPLAY_COMMAND_START` (`CMD_START`=4) for several frames so the m68k installs the hook (idempotent), then `DISPLAY_COMMAND_CONTINUE` (`CMD_BOOT_GEM`=2) for several frames, then loop forever pumping `controller_poll` + `writeBtJoyState`. **Burst both commands** — a single sentinel write can race the m68k's vsync-paced `check_commands` and be dropped (symptom: firmware-load message flashes, then the terminal returns).
- `main.s` `check_commands`: `CMD_START` does `bne .no_start / bsr rom_function / bra bypass`. `rom_function` runs the installer **once** via a **PC-relative** `userfw_installed` guard — an absolute sentinel write here would bus-error. `boot_gem` is just `rts`; the cartridge runs as `CA_INIT` (header bit 27), the stack is balanced through `pre_auto`→relocation→print-loop, so `rts` returns to TOS and continues to the desktop. `main.s` also has an early CA_INIT `cmp #CMD_BOOT_GEM; beq boot_gem` so a warm ST reset (RP keeps the sentinel latched) goes straight to the desktop with the pad. `emul_start` **zeroes the sentinel before `init_romemul`** so a stale `CMD_BOOT_GEM` in SRAM can't make the first boot skip the terminal (`chandler_init` zeroes only the reserved slot, not the sentinel).

### Shared-variable byte order
`firmware.py` packs little-endian words and the cartridge bus per-word swap cancels at the word-**value** level, so `SET_SHARED_VAR(idx, V)` makes the m68k `move.l SHARED_VARIABLES+idx*4` read back `V`. Slots used: **3** = joystick byte (LSB at `$FA201F`), **4** = connected flag (`$FA2023`), **5** = mouse packet (`$FA2024`), **6** = VBL/ETV hook flag (`$FA202B`), **7** = joystick-enabled flag (`$FA202F`, exit banner only), **8** = Xpad-enabled flag (`$FA2033`, read by the userfw cookie installer and the exit banner). A direct inline store must match SET_SHARED_VAR's layout: low word at `slot+2`, high word at `slot+0`.

### "No terminal on boot" — disambiguate three distinct causes (healthy UART each)
1. **Desktop loads but broken/corrupt** (cursor jumps, unusable) → **mouse-flood**: `writeBtMouseState` must gate on `st.connected` (has regressed twice).
2. **Clean desktop, no terminal, cartridge appears absent** → **served too late**: TOS scans `$FA0000` very early; anything delaying `emul_start` before `init_romemul` (or heavy blocking pre-serve UART on debug builds) pushes serving past the scan window. Keep `main.c` and pre-`init_romemul` `emul_start` lean; the per-entry `aconfig` lookup dump and the `gconfig`/`aconfig` `settings_print(NULL)` dumps were removed for this reason. The CMake `_DEBUG` bug above made *every* build pay this UART cost.
3. **Clean desktop, no terminal, RAM mirror byte-perfect** → the **serving-path layout bug**: see below.

### The ETV serving lesson (function vs inline)
Publishing the hook-mode flag via a `static void writeHookMode()` **helper function** deterministically broke ROM serving on **debug** builds (ST boots to a clean GEM desktop, no terminal) while release builds were fine. Proven — over ~15 hardware images + UART probes — **not** to be timing (a build with *less* pre-serve logging still failed), heap growth (capping the heap didn't help), mirror corruption (probes: header + sentinel stay byte-perfect through the app loop), the sentinel, or the toolchain (**14.2 and 15.2 fail identically**). Root cause never fully explained — a binary-layout sensitivity on the autonomous PIO/DMA serving path. **The fix that works everywhere: publish the flag inline (direct `volatile uint16_t` stores) instead of via a single-use function.** If a tiny addition to `emul.c` ever breaks serving in a debug build again, suspect this class and prefer inlining over a new helper. (Full write-up in the agent's memory: `sidepad-debug-serving-gotchas`.)

### Other gotchas
- Bluepad32's CMake defaults to `pico_cyw43_arch_none`; `rp/src/CMakeLists.txt` patches it at configure time to `pico_cyw43_arch_lwip_poll` so it coexists with lwIP without modifying the submodule.
- Once a controller connects, the terminal counts down `SIDEPAD_AUTOEXIT_SECONDS` (10) then exits to the desktop as if ESC was pressed (any key/controller input cancels, stickily; a key pressed before a pad connects cancels it too, so it never starts).

### EmuMD (`mdfw.ini`, `emu/`)
`make emu` runs the real firmware in Hatari through [EmuMD](https://neilrackett.com/atarist/emumd) (submodule `emu/emumd`; `EMUMD=../emumd` for a checkout); `make emu-test` (`emu/test.sh`) is the end-to-end test of everything above: four slots, a second pad, rumble out and back, the safety stop not cutting in while held. EmuMD stands in for the template's hardware and, with `[bluetooth]`, for Bluepad32: controllers come from a script (`-O pads=FILE`, format in `emu/test/pads.txt`), and every rumble and LED call is logged as `Bluepad32: pad N ...`. Things that are easy to break:
- **A folder as drive C:.** `mdfw run --harddrive DIR` gives the ST a GEMDOS drive beside the firmware, whose boot still runs first (EmuMD from `b2d60ff`; before that the drive took the cartridge's first 1 KB, where `main.s` boots). Drop programs into `DIR`, or into `DIR/AUTO`. It needs TOS 1.04 or later. Hatari loads programs from it in no emulated time, so the resident never sees an opener's parent run between two AUTO programs, and SBTEST's "a program that ends without closing" fails from C:. The tests use floppies (`emu/test.sh` builds one with mtools); `XPADTEST.PRG` runs from its `AUTO` folder once the auto-exit has left the terminal.
- **No `-V` in the test.** DPRINTF output lands in the middle of the ST's console lines. Everything the test checks is logged without it; use `-V` by hand to see `Xpad: req at` and `Rumble:` lines.
- **Host builds need host-safe code:** cartridge-window addresses are `uintptr_t`, not `uint32_t` (`chandler.c`, `display.c`, `emul.c`): the same width on the RP2040, whole on a 64-bit host. `tprotocol.h`'s `strh` is behind `__arm__`. `network_scan()` has no nested functions. `u8g2_d_setup.c` is left out of the host build (it names drivers this u8g2 lacks; the device's linker drops it). Offsets computed as `(uint32_t)&sym - XIP_BASE` are fine: they wrap back to the right value.
- `controller_init()`'s `initialized` guard survives an EmuMD reboot (statics persist there), so a reboot that is not to the Booster would leave Bluetooth down in the emulator. Real hardware resets the chip, so this is emulator-only.

### The Mega STE cache (`userfw.s`, `sbtest.h`)
- **The problem:** with a Mega STE's cache on (`$FFFF8E21` bit 0, which programs that want speed turn on), the cache keeps copies of what the cartridge said.
  - Reads of the window come back stale.
  - Repeated ROM3 words never reach the RP.
  - On hardware, Orb at 16 MHz with the cache went silent, apart from the odd spike. md-devops (GEMDRIVE, the Runner) hit the same thing on its Mega STE.
- **Why EmuMD can't show it:** Hatari's cache leaves the cartridge out (`MegaSTE_Cache_Addr_Cacheable` in `hatari/src/m68000.c`).
- **The fix, as md-devops does it:**
  - The installer finds `_MCH` = `$00010010`, turns the cache off while it works, and puts the byte back at `.uf_done`. After a warm reset, a Mega STE can still have its cache on.
  - On a Mega STE it sets `res_mste`. `res_tick` then wraps every hook tick: it pushes the byte, does `bclr #0`, does the work, and puts the byte back.
  - The CPU speed is never touched. Turning the cache off empties it, so a program gets it back cold 50 times a second, a small cost.
- **The test programs** (SBTEST, SBYM) read the window only through `cart()` (`SB_HDR`), in supervisor mode with the cache off.
- **Not covered:** the stream output's Timer A interrupt reads the ring itself, at every sample. So `ADLIB_OUT_STREAM` on a Mega STE with its cache on would play stale samples. AUTO picks the DMA there, so only a program that asks for the stream gets it.
- **Reproduced in a patched Hatari.** One line in `MegaSTE_Cache_Addr_Cacheable` made reads of `$FA0000-$FBFFFF` cacheable, in a local copy of EmuMD's Hatari passed to `mdfw run --hatari`; the fork itself is unchanged. SBTEST then ran on a Mega STE under TOS 2.06.
  - Without `res_tick`: SBTEST at 16 MHz with the cache on gave levels of 0, and "show the notes" and "the bass drum" failed. That is the hardware's silence.
  - With it: every check passed, with one session per program.
- **Verified on hardware.** On a Mega STE, SBTEST at 16 MHz with the cache on passes every check. Before the fix, Orb was silent there.

### Mouse speed is per injection
`SIDEPAD_MOUSE_MAX_SPEED_VBL` and `_ETV` are pixels per injection at full deflection, so the cursor's real speed is that times the hook's rate: 50 Hz on ETV, the display's rate on VBL (50, 60 or 71 Hz). Both were tuned by hand at 20 while ETV wrongly injected at 12.5 Hz (see above). VBL stays 20 (1000 pixels a second at 50 Hz). ETV is now 5, the same 250 pixels a second it was tuned at. They are separate because they were tuned separately. Fractions of a pixel are carried from frame to frame (`mouseAxisDelta`), because at 50 Hz whole pixels alone would make the slowest speed 50 pixels a second. Retune on hardware if it feels wrong; anything timed in real seconds should use `_hz_200`, as rumble does.

### Known limitation (by design)
Injection rides the IKBD `joyvec` path. Games/demos that read the joystick straight from the IKBD ACIA interrupt (e.g. the Blood Money demo) bypass `joyvec` entirely and **will not see the pad**; tools that go through `joyvec` (PP's JOYMOUT, most games — Duke Nukem works in ETV mode) do. Separately, joystick-1 fire is physically wired to the **right mouse button** at the IKBD, so synthesised fire also shows as a right-click — expected ST hardware behaviour.

## MD/SideBlaster DMA sound emulator (`target/atarist/blaster/`)

Phase 1 of MD/SideBlaster: `DMAEMU.PRG`, a standalone AUTO-folder TSR that makes a plain 68000 ST look like it has STE DMA sound, for software that checks `_SND`. It is not part of the UF2 or the release. It sets `_SND` bit 1 (making a cookie jar on TOS 1.00 to 1.04, which have none), publishes its API as the `SBLA` cookie (`struct blaster_api` in `src/blaster.h`), and hooks `$8`. Its internals, which the C and asm halves share, are `src/blaster_emu.h`. Supervisor data accesses that fault in `$FF8900-$FF8925` are emulated against a register model (`dmaregs.c`). Playback runs from Timer D at 6269 Hz through the YM's three channels (`replay.S`, `backend_sw.c`). `_MCH` is left alone. It refuses on a non-68000, when it is already installed, when `_SND` already has DMA, and when a probe read of `$FF8901` works (real hardware).

- **Build and test.** `make blaster` builds `dist/DMAEMU.PRG`, `DMATEST.PRG` and `SNDCLR.PRG`, and the OPL's `SBTEST.PRG` and `SBYM.PRG`. `make blaster-test` runs the host tests and then the Hatari matrix (`test/run-hatari.py --matrix`): ST on TOS 1.02 (with a warm reset), 1.04 (DMAEMU run twice) and EmuTOS; STE on 1.62 as the reference, and twice more with DMAEMU standing aside. `make -C target/atarist/blaster/test test` is the host test and runs in CI. TOS images come from `$TOS_DIR`, else `../atarist-chorensha/tmp/tos`. `run-hatari.py --record X.wav` captures the sound of the timed tests.
- **DMATEST is the spec.** Every test must pass on the STE reference without DMAEMU, and on an ST with it. When the two disagree, Hatari's STE (`hatari/src/dmaSnd.c`) is right and the model is changed. That is how these were found:
  - the bytes between registers read `$FF` (the high bytes of the control and mode words read 0);
  - the counter reads as the frame start while stopped;
  - `start == end` with loop off does not start;
  - Timer A counts the falling edge of "DMA sound active" (frame end, and a stop) with AER bit 4 clear, and the rising edge (start, loop) with it set.
- **The 68000's bus error frame can't be trusted piece by piece.** These facts come from Hatari's cycle-exact 68000 core, the `_14` handlers, not the 68010's `_13`:
  - The stacked PC is 2 to 10 bytes past the start.
  - IR is the next instruction's opcode after a byte or word move to `-(An)`.
  - An may or may not have been stepped, depending on the form.
  - `move.l` to `-(An)` faults on its low word, at EA+2.
  - `clr` reads first, so it faults as a read.

  So `decode.c` decodes every possible start and takes the one whose recomputed address is the address that faulted. IR and the predicted PC only break ties. It sets An from that address, keeping all 32 bits, because code that did `lea $ffff8905.w,a0` expects `$ffff8906` back. `test/decode_test.c` has a case for each quirk.
- **Hatari runs for testing must pin the CPU.** Use `--cpulevel 0 --compatible on --cpu-exact on` with a HOME of the run's own. `--configfile` only adds to the user's config, and that is a Mega STE with a hard disk. Hatari will not run TOS 1.04 or older on an STE, so the probe is tested by `SNDCLR.PRG` hiding the STE's DMA bit from `_SND`.
- **gcc 4.6 and libcmini.** libcmini's `offsetof` is not a constant expression to gcc 4.6, so the layout asserts use `__builtin_offsetof`. Its TOS call macros return values that `-Werror` rejects as unused; `main.c` goes through `say()`.
- **Measured** with DMATEST's bench, in Hatari on an 8 MHz ST:
  - **Replay:** 31.5% of the CPU mono and 36.3% stereo, at any rate. That is about 400 cycles a tick, the YM writes included.
  - **A register access:** about 4,900 cycles a write and 5,100 a counter read, against 120 for a bare bus error.
    - It was 11,600 before the decode cache. That cache is keyed by stacked PC and only used if IR and every word of the instruction still match.
    - What remains is plain C overhead: about 2,400 cycles in `decode_fault`, 1,000 in `execute`, 700 in `matchEa`, 600 to 1,100 in the register model and 520 in the asm stub.
    - The next step, if it is needed, is an asm fast path for `move.b/w` Dn or `#imm` to and from abs.w, and a byte fast path in the register model.
  - **How to profile:** use Hatari's debugger. `--parse` a file holding `profile on` and `b ($4ba).l > N :once :file stop.ini`, where `stop.ini` holds `profile save prof.txt`. Then map the addresses with the PRG's DRI symbol table. Text symbols are offsets from the text start, which is the API address printed at install, minus `_api`'s offset, minus the text length.
- **Real software.** STDL's `LOOPWAVE.TOS` on an ST with DMAEMU picks `stdl-dma`, plays its sample and finishes. Not yet tried: GEM sample players, STE tracker replays, MiNT and MagiC (none are available here; check the `$8` XBRA chain still reaches `SBLA` after they boot).
- **Limitations:**
  - **The YM belongs to the replay while it plays.** A program's own YM music clashes with it, and our interrupt can change a YM register selection under code running below IPL 6.
  - **Timer A handlers.** A long one that does not lower the IPL stalls the replay. A Timer A event that arrives while it is masked is delivered at the next Timer D tick, up to 160us later, not at once.
  - **The serial port** is unavailable during playback. Its baud rate comes back afterwards: the rate `Rsconf(-2)` reported at install from TOS 1.04 on, otherwise 9600.
  - **Not supported:** GPIP7, software that does not check `_SND`, and software that probes `$FF8900` through a bus error handler of its own.
  - **Other instructions.** Anything the decoder does not do (indexed modes, `ori`/`andi`, `movem`, `-(A7)`) is logged in `blaster_log` and bombs, as on a plain ST.
  - **Speed.** The output runs 0.17% fast.
  - **A start is 10 ms late.** The YM is quiet at the bottom of its range and the replay's silence is the middle, so jumping from one to the other clicked (it was heard in Flashback). The ramp ISR in `replay.S` (`replay_isrRamp`) plays samples from -128 up to 0 over 65 Timer D ticks first, while the counter stands at the frame start, then puts the replay ISR in `$110`. A mode change during the ramp only changes which replay ISR it hands over to.
- **Phase 2** (the Multi-device backend) has started with the OPL3; see the next section. Its other half, the RP doing DMAEMU's replay, is not started: see "Not done yet".

## MD/SideBlaster OPL3 (`rp/src/sound.c`, `sbstream.c`, `rp/src/opl/`, `userfw.s`)

An OPL3 (and so an OPL2, drums included) for ported games, played by the RP and heard through the DMA of an STE, Mega STE, TT or Falcon, through the YM of any ST, or mixed by a program into its own sound. Programs reach it through the `SBLA` cookie, version 2 or later with the OPL2 flag (`struct blaster_api` in `target/atarist/blaster/src/blaster.h`; DMAEMU.PRG's version 1 has no OPL), by way of `adlib.h` beside it: `adlib_init`, `adlib_open`/`adlib_open_as`, `adlib_write`, `adlib_outb`/`adlib_inb` (PC port numbers), `adlib_delay_us`, `adlib_read` for a program's own mixer, and so on, named so a PC AdLib or Sound Blaster driver switches across in a few lines. Its comment is the porting guide. Most engines write the chip through one function of their own (id's `alOut`, Chocolate Doom's `OPL_WriteRegister`, STDL's `STDL_OplWrite`), which becomes `adlib_write`; raw port code is usually Watcom/MSC `outp`/`inp` or Borland `outportb`/`inportb`, a `#define` each. One file defines `ADLIB_IMPLEMENTATION` before including it. SBTEST, SBYM and Orb all use it. On a real Mega STE (8 MHz, and 16 MHz with the cache on) and TT, on 2026-12-15: SBTEST passes, its DMA rates and mix included; Orb sounds right; Keen (Omnispeak through STDL) plays its FM music with the pad working; Simon mixes the OPL under its speech. The plain ST's outputs, the notes and the stream, are verified in EmuMD only.
- **Porting a program onto it is the `sideblaster` skill** (`.claude/skills/sideblaster/SKILL.md`): both routes, with STDL and with `adlib.h`, MIDI, the outputs, the pitfalls the ports hit, and testing in EmuMD. Change it with the API, the outputs or their costs.
- **`blaster.h` and `adlib.h` are BSD-2-Clause**, the licence text in each, so a program of any licence can copy them in (STDL is LGPL, plenty of ports are GPL-2.0-only, games may be closed); the rest of the repo is GPL-3.0-or-later. Keep them to the API: anything only DMAEMU.PRG needs goes in `blaster_emu.h`, which is GPL-3 and includes `blaster.h`.

- **The chip** is DOSBox's dbopl, in Chocolate Doom's C translation as Omnispeak carries it (`rp/src/opl/`, GPL-2.0-or-later).
  - It replaced emu8950, whose fast renderer had no rhythm mode and no OPL3.
  - It renders straight at the DMA's 25,033 Hz: `Chip__Setup(&chip, SOUND_RATE)`. That halves the work of rendering at 49,716 Hz and averaging down.
  - **It always runs at that rate, whatever the output.** `Chip__Setup` is never called once core 1 is running. Its attack-rate search is millions of loop passes, so it was put on core 0 at start-up. Calling it on core 1 when a session opened stalled core 1 for 12 frames in EmuMD and cut the first 82 ms of every session.
  - `GenerateBlock3` (stereo) runs while the NEW bit is set, `GenerateBlock2` (mono, copied to both sides) while it is clear.
  - **The C translation aborted on rhythm mode.** `Channel__BlockTemplate`'s switch had `default: abort()` with no cases for `sm2Percussion`/`sm3Percussion`, which DOSBox's C++ let through; Doom never enables rhythm mode, so nobody saw it. Fixed in place, with a comment. The rest of the file is unchanged.
  - **Its speed on the RP2040:** it is the plain per-sample renderer, not the asm-optimised one emu8950 had. Run from flash at `-Os`, it stuttered on a Mega STE (a core 1 peak of 994 per mille). `dbopl.c` and `sound.c` are now built at `-O2` and run from RAM. On 2026-12-15, SBTEST's music peaked at 599 per mille on a Mega STE and 469 on a TT, with a slowest render of 41 and 53 samples a ms, against the DMA's 25: 1.6 to 2.1 times what is needed. That is less headroom than before the low-pass that the lower DMA rates and the mix go through, which SBTEST also plays (537 and 358 per mille, 46 to 70 samples a ms). If a heavier program is too slow, see "A higher clock" under "Not done yet".
  - Its tables and chip cost about 14 KB of RAM. `PBUF_POOL_SIZE` dropped from 12 to 4 (`rp/src/lwipopts.h`) to make room, because lwIP's pool is never used here.
- **The pipeline.**
  - Core 1 writes what the output wants into a 16 KB ring in the cartridge window. For the DMA that is 8-bit stereo, a word a frame, `left << 8 | right`, because the window swaps the bytes of each word. The header is at `$FA2400`, the level records at `$FA2500`, the ring at `$FA2800`.
  - `rp/src/include/sound.h` is the layout, mirrored by hand in `userfw.s` (`SB_*`).
  - Core 1 keeps a lead rendered ahead of the read offset the ST reports (`SOUND_LEAD_BYTES` for the DMA at 25,033 Hz). The resident copies what has been played into a RAM buffer (4 KB at 25,033 Hz) that the DMA loops over, or that the program's mixer reads (the mix). So the ST's clock paces the RP, and the two can't drift. The copy is 32 bytes a `movem` pair.
  - **The level records' size is the RP's.** `configure` picks a power of 2 of ring bytes for each output and writes its shift to the header (`SOUND_HDR_LSH`), which the hook reads each tick. The resident settles the output and its rate (`sb_openas`, which knows the machine: the Falcon's missing 6,258 Hz, Timer A's steps) and the RP takes them as sent, so nothing is reckoned on both sides.
  - A loud mix squashes through a soft knee in `to8` rather than clipping. `to8` rounds: truncating turned a near-silent mix (a sixteenth of a level below zero) into a flicker between -1 and 0, which a stream's YM table made a steady rustle.
- **Timing of writes (`sbstream.h`).**
  - A program calls `adlibWrite` as its driver runs, and `adlibDelay(us)` as time passes between its ticks. The resident queues both in RAM: a 4 KB word queue after the output buffer, with bank and delay markers.
  - **Delays are held back until the next write** (`SB_PEND`, `sb_flush`). The program's time moves at once; the queue gets one delay before a write, however many calls made it. Keen's driver says every 560 Hz tick, most with nothing written, and queuing each cost about 4% of an 8 MHz ST. What is held back at a session's end goes before the next one's reset event: dropping it left the queue's time behind the program's, and every write of the next session was played late.
  - Once a hook tick, `sb_send` sends the queue as an `APP_SB_STREAM` frame. The frame carries the read offset, the offset being heard, and the program's stream time now and at the frame's first event.
  - The RP places "now" `SOUND_LATENCY` frames (about 143 ms) after what is being heard. It smooths the offset, so a program tick either side of a hook tick doesn't reach the music. It follows the DMA's clock, so there's no drift. A program that never delays has its writes played a latency after the tick that sent them.
  - Writes are applied at their exact frame: rendering stops at the next event, in steps of at most 64 frames.
  - **The latency's slack (768 frames) is measured, not guessed.** With 256 frames of slack, a VBL-driven player beating against the ETV hook (with `_hz_200` in 5 ms steps) had writes up to 256 frames late. `SOUND_HDR_LATE` and `SOUND_HDR_WORST` count them.
- **Outputs (`adlibOpenAs`, `SOUND_OUT_*`).** The program chooses; there is no setting in the terminal. `adlib_open` is AUTO: the DMA where `_SND` has it, the notes otherwise. Every frame carries the output and its rate.
  - **`adlibOpenAs` while open moves the music**, without resetting the chip: the API writes what it wants into `SB_REQ` in one `move.l` (output, a byte for it, rate), and the hook, seeing it differ from `SB_RUN`, stops the old output and starts the new. The RP plays what was waiting for its time at once (`sbstream_flush`) and carries on at the new output's latency. A new session (opened while closed) queues a reset event instead.
  - **The hook stops the DMA only if it is still playing its buffer** (`sb_stop` reads the frame start). A game's mixer can have taken the DMA before the hook's next tick: STDL's voices do, when the music moves into them.
  - **Why:** STDL used to close and reopen on the move, which reset the chip, so it kept every register and wrote them all again, with a flag for writes made meanwhile.
  - **DMA**, as above, stereo at 6,258, 12,517 or 25,033 Hz: the nearest to the program's `hz`, and 0 is 25,033. A Falcon has no 6,258, so the installer notes a Falcon (`res_falcon`, from `_MCH`) and `sb_openas` gives it 12,517, as STDL's `stdl_dma_nearest` does. Below 25,033 the mix goes through the stream's low-pass (below) on each side and is sampled at the rate. The ST's buffer (`SB_DMASK`) and the RP's lead are cut to match, so the latency is the same at every rate. Measured by SBTEST's bench on an 8 MHz STE in EmuMD: 4.5% of the CPU at 25 kHz, 2.8% at 12.5, 2.0% at 6.25. That is the hook's copy, plus a fixed cost of about 1.5% for its frame and the levels.
  - **Mix** (`BLASTER_OUT_MIX`, `adlibRead`). Mono signed bytes at the program's rate (2,410-25,033 Hz, 0 is 12,517), low-passed in the same way, for a program to mix into its own sound. It is laid out as the DMA is: the hook keeps a RAM buffer of up to 82 ms full from the ring (the largest power of 2 no more than hz/12 bytes), and the program's mixer calls `adlibRead(dst, frames)`, which copies from it and returns how many frames were the OPL's. Where the buffer runs dry, the rest are silence and the read offset doesn't move, so the music waits rather than skips. How far it has read, one word (`SB_RD`), is where the hook refills, so the program's clock paces the RP. The program's own buffer isn't counted in "heard".
    - **Why:** an STE game has one DMA, and music that takes it leaves no room for its sound effects. The mix leaves the DMA, the YM and the timers alone, so it works on any machine and with any mixer, at its rate. STDL mixes it as one more voice.
    - A ring frame is one byte, so the ST's byte k is the RP's k ^ 1 (`emit`). The lead and the latency are the DMA's.
    - **`adlibRead` reads only RAM**, never the window, so any mode and any machine can call it, a Mega STE with its cache on included. The first version read the ring in place, turning the cache off around it, which needed supervisor mode on a Mega STE; and the Xpad lesson (above) is not to have programs read the window. It copies longs when its offset and `dst` are both even.
    - SBTEST runs a mixer of its own: a mono DMA buffer at 12,517 Hz refilled from a `_vblqueue` slot. It starts a note on the DMA, takes the DMA for its mixer and moves the music into it, the note held, and `sbtest.py` checks the note is still there 0.5 s on. The mix and that mixer cost 4.1% of an 8 MHz STE: the hook's copy into RAM is the 1.2% over the old in-place read.
  - **Notes** (`ymconv.c`). 200 times a second the chip's state becomes a YM register set: the three loudest carriers as tones, at the pitch of their F-number, block and multiplier, and as loud as their envelope; rhythm mode's hi-hat, snare and cymbal as noise. A voice keeps its YM channel while it stays among the three. The hook writes registers 0-10 for `_hz_200`'s now, under IPL 7, keeping the mixer's port bits. The sets are taken through the same phase accumulator as a stream's samples, with a render chunk ending on each set's sample, so the chip keeps its true rate and stream time is always samples at 25,033 Hz. About 1.5% of an 8 MHz ST.
  - **When the ST reads past what is rendered** (notes and a stream read by the clock; a flash write can pause core 1 for longer than the 30-40 ms lead), `fill()` carries on from the ST's offset rather than a ring behind it.
  - **Stream.** The 25 kHz mix goes through an 8-pole Butterworth low-pass at 0.42 of the program's rate (`lowpass`, four biquads in Q14, designed when the session opens, a state for each side), is sampled at that rate, and each sample becomes three YM volumes (DMAEMU's `ymtab.h`).
    - **Why the filter:** averaging the samples between frames left aliasing 20 dB below the music; the filter puts it about 38 dB down. SBYM plays a 5 kHz note, which 8 kHz can't carry, and `sbymtest.py` checks it's at least 30 dB below a normal note.
    - **The YM table comes from a real ST's measured mixing** (`blaster/tools/ym2149_fixed_vol.h`, Paulo Simoes's measurements, from Hatari, GPL-2.0-or-later). The YM's three channels share one output and don't simply add, so a table built by adding each channel's curve went up and down by up to 28 levels in 255 near the middle. That magnified every small change. The table now never goes down, and steps by at most 3.4 levels there. DMAEMU's replay uses the same table.
    - **What 8 kHz leaves:** nothing above about 3.4 kHz, and images above 4 kHz from the YM holding each sample, about 14 dB below the music. Only a higher rate moves them. Hatari doesn't filter them; a real ST's output and speaker soften them.
    - A ring frame is 16 bytes: `$08 0 a 0 $09 0 b 0 $0A 0 c 0` and four spare.
    - **Timer A** in delay mode at /4 plays it: 614,400 Hz over the data, 2,410-19,820 Hz. `sb_isr` writes each long to `$FF8800`, a select and its value, in one `MOVE.L`.
    - It saves one register: its read pointer is read PC-relative and stored through an address `sb_install` patches in (`sb_isr_store`).
    - It costs about 280 cycles a sample, measured by `SBYM.PRG`'s bench in Hatari: 22% of an 8 MHz ST at 6 kHz, 28% at 8, 35% at 10, 44% at 12.5.
    - Timer A's vector (in the handler's XBRA header), control, data, enable and mask bits are put back on close.
  - **Not Timer D**, which clocks the serial port: a stream must leave the modem port, and COMpad with it, working. The first version took Timer D. SBYM checks Timer D's settings don't move during a stream. md-doom clocks its YM samples from Timer A too, but owns the machine; its 68-cycle handler keeps a register and the MFP in auto-EOI, which a resident can't.
  - **The ETV hook lowers the IPL to 5 while a stream plays**, and puts TOS's back before it chains. Without that, Timer A waited out every hook tick inside TOS's Timer C interrupt (every MFP interrupt needs the CPU below IPL 6), lost about two samples a tick, and the music played 1.5% flat. Timer A outranks Timer C in the MFP, so Timer C's in-service bit doesn't hold it back.
  - **The YM belongs to the OPL** while it plays without DMA. A program writing the YM below IPL 6 can have its register select changed under it by the stream's interrupt. TOS writes the YM at IPL 7.
  - **A cookie jar on TOS 1.00-1.04**, which have none: `install_cookie` makes one of 16 in the resident's block, with a `resvector` handler that empties `_p_cookies` at a warm reset. So `SBLA` (and `XPAD`) are there on those too.
- **Detection and the API.**
  - `adlibStatus` fakes the timers from register 4. A started, unmasked timer's flag is set at once, which is all AdLib detection looks for, and the low bits read 0, as an OPL3's do.
  - Timer registers 2-4 never reach the RP. `adlib.h`'s `adlib_outb` and `adlib_inb` take PC port numbers (`$388`-`$38B`; only the low two bits count), as inlines over `adlibWrite` and `adlibStatus` with a latch of their own. They and `adlib_open` were entry points in the resident until the cookie was cut to what only it can do.
  - Every entry point only touches RAM, so user mode or an interrupt can call it. Writes made while the device is closed are dropped, but they still drive the status, so detection works before it is opened.
- **Levels for visualisers.**
  - Every 512-frame block (20 ms), core 1 writes a record: the whole mix, a beat (the bass's jump over its recent average), four bands from one-pole filters, and the 18 channels' carrier envelopes.
  - The resident copies the record for the block being heard into RAM each tick (`res_levels`, pointed at by `SBLA`'s `levels`), so a picture keeps time with the sound despite the latency.
  - Levels are 0-255 in 3/8 dB steps.
- **A program that ends without closing** is closed by the hook. The first tick after it opens notes the running process's parent, and when that parent runs again, the opener is gone. A program that stays resident to play from interrupts would be closed too.
- **Core 1** otherwise works as step 1 had it:
  - it starts after the settings save and before the `CMD_START` bursts;
  - `flash_safe_execute_core_init()` is called;
  - it has its own ROM3 reader (`commemul_pollFrom`) and parser;
  - `chandler_ignore($5852, $585F)` keeps the frames from core 0.
- **Core 1's lessons.**
  - **The idle check must be signed and taken after the poll.** `t0 - lastFrameUs`, with `t0` read before the poll and `lastFrameUs` stamped during it, wrapped to an age of hours on every big frame. The stream then closed and reset the chip mid-song. On hardware the microsecond clock moves during almost every poll.
  - **The parser drops a size no frame can have.** A lost ROM3 sample can put a payload word in the size field; read on for 32K words and it swallows every frame meanwhile. Core 0's `tprotocol_parse` sees our frames too (`chandler_ignore` drops them only once parsed), so it has the same check, against `MAX_PROTOCOL_PAYLOAD_SIZE`, rather than writing past its payload.
  - `SOUND_HDR_BAD` counts our frames that failed their checksum. `SOUND_HDR_OPENS` counts sessions: more than one per program run means the stream dropped.
  - Whether core 1 keeps up on hardware: `SOUND_HDR_SPEED` and `SLOWEST` are samples rendered a millisecond (the DMA needs 25), and `GAP` is the longest it went without reading the ST's frames, in ms. SBTEST and SBYM print them.
- **Testing.**
  - `make -C rp/test test` includes `sbstream_test.c`: the timing (560 Hz ticks through a 50 Hz hook, no-delay programs, a slow start, reordering, overflow, lulls) and the levels. And `ymconv_test.c`: the notes' pitch, loudness, the loudest three, a released note going, a voice keeping its channel, and the hi-hat as noise, through the same dbopl.
  - **A slow start used to move the first note.** A program that opens, then prints or loads before its music, has a stream time that stands still for a few frames. The anchor taken from the first frame was a tick off, and smoothing walked it into place while the first note went out. Until the stream time first moves, the RP now follows now on every frame (`sbstream`'s `moved`).
  - **A lull used to hold the next write.** Positions are 16-bit frames, which wrap every 2.6 s, and each write was kept no earlier than the last one placed, so that a smoothing step back can't reorder them. After 1.3 s with nothing written (a quiet stretch of a game, or a level loading), the last one read as later than the new one, which was held until the count came round again, up to 1.3 s, with the writes after it bunched behind. In Keen, effects after a quiet spell came late and together, and the level music started 0.4 s late. The clamp now applies only while earlier writes are still waiting.
  - `make emu-sbtest` (`emu/sbtest.sh`) runs `SBTEST.PRG` from AUTO in EmuMD's STE, records the sound, and `emu/sbtest.py` checks it. It covers detection, the levels and exit-without-close, then pitch, OPL2 mono, OPL3 stereo separation, MIDI, and every step's timing to within 25 ms of where `adlibDelay` put it.
  - `make emu-sbymtest` (`emu/sbymtest.sh`) runs `SBYM.PRG` on EmuMD's plain ST, and `emu/sbymtest.py` checks the recording. It covers `adlibOpenAs`, exit-without-close, the notes and an 8 kHz stream (pitch to a tenth of a hertz, since a stream that loses interrupts plays flat, and timing), the serial port's Timer D, and the CPU bench. `TOS=…/tos104uk.img` runs it on a TOS with no jar.
  - SBTEST and SBYM share their helpers, notes and drums through `blaster/test/sbtest.h`, which takes the RP's header layout from `sound.h`; the two checkers share `emu/sbaudio.py`.
  - **Exit-without-close runs inside each test.** `runLeaver` starts a child process whose text is a function of the test's own (Pexec 5, `p_tbase` set, then Pexec 4), as the removed built-in loader did. The child opens, starts a note and `Pterm0`s; the resident closes it when the test, the opener's parent, runs again. It used to be `SBEXIT.PRG`, run from AUTO first. The test frees the child's basepage and environment after it, as TOS before 1.04 leaves them to the parent; where TOS has freed them, `Mfree` refuses. Passes in EmuMD under EmuTOS, TOS 1.04, 2.06 (Mega STE) and 3.06 (TT).
  - **Each writes its lines to `SBTEST.LOG` or `SBYM.LOG`** in the current folder as it ends: the program's own from the desktop, the boot drive's root from AUTO. Kept in RAM until then (8 KB), so the disk is never touched while the tests are timed. A program that crashes writes nothing.
  - **Don't trust timing from a fast-forwarded EmuMD.** `mdfw run --headless` turns fast-forward on. Core 1 is a free host thread that falls behind emulated time, so writes go late, and ROM3 samples can be lost from EmuMD's 4096-entry history. Add `-- --fast-forward off` for real time. `emu/sbtest.sh` is short enough not to mind. `emu/sbymtest.sh` runs in real time: the notes are rendered only 40 ms ahead, and a fast-forwarded ST outruns them.
  - Hatari turns the DMA's start into 30 ms of DC on its output; `sbtest.py` looks past it.

## MD/SideBlaster MIDI (`rp/src/oplmidi.c`, `genmidi.h`, `userfw.s`)

General MIDI played on the OPL3, as a Sound Blaster's FM chip played what a PC game sent its MPU-401. It came from the review of xrip/pico-386 on 2026-12-13; pico-386's own sampled synth needs an RP2350, 16 MB of flash and a bank made from Microsoft's `gm.dls`, which can't be shipped.

- **The API.** `SBLA` version 3 (`BLASTER_VERSION_MIDI`) adds `BLASTER_FLAG_MIDI` (16) and `midiWrite(byte)` at offset 48 (`API_MIDI`). `adlib.h` has `adlib_has_midi()`, `midi_write(b)`, and an MPU-401 UART-mode shim, `mpu401_outb`/`mpu401_inb`, for `$330`/`$331`: every command is acknowledged (`$FE` on the data port), and the status always says ready, so detection passes. A program opens as for the OPL and times MIDI with `adlib_delay_us`; bytes sent while closed are dropped.
- **The stream.** A byte is one word, `$FFbb`, queued by `sb_midi` as a write is (after `sb_flush`): a write to register `$FF`, which no OPL3 has. `sb_write` drops a program's writes to `$FF` and `$1FF` so that none is taken for MIDI, and `apply` in `sound.c` hands every `$FFxx` word to `oplmidi_byte`, whatever the bank. Nothing between the two knows MIDI from a write. A first version sent a marker word and then the byte, which needed both kept together in `sb_send`'s frame cut and its event loop (a byte of 3 read as a delay), and in `sbstream_frame`.
- **The player** is Chocolate Doom's `i_oplmusic.c` cut down to the MIDI events (`oplmidi.c`, GPL-2.0-or-later): DMX's Doom 1.9 voice allocation, 18 voices in OPL3 mode, drums on channel 10 (keys 35-81), program change, volume, pan, all notes off, reset controllers and the pitch bend's top byte. It parses the bytes itself: running status, real-time bytes ignored, SysEx skipped. Its chip setup (OPL3 mode, waveform select) waits for the first message, so a program that writes the OPL itself never meets it. A session's reset event resets it as well as the chip. It runs from flash: it is called once a byte, not once a sample. Its state is 720 bytes of RAM.
  - **Stereo** is as Chocolate Doom's `opl_stereo_correct` has it, since DMX had left and right swapped.
  - **A fix of ours:** a voice reused for a note on the same instrument kept its old pan. `voice_key_on` now sets the pan when it differs.
- **The bank** is Freedoom's `GENMIDI` (freedoom-0.13.0, BSD-3-Clause; its licence is in `genmidi.h` and the README), 175 instruments of 36 bytes, 6,300 bytes of flash. `tools/genmidi.py` makes `genmidi.h` from a WAD or the lump. Most of its instruments are two voices, and most play an octave down from the note (DMX's offsets of -12), which the tests allow for.
- **MIDI and the OPL share the chip**: a program uses one or the other.
- **Testing.** `rp/test/oplmidi_test.c` checks the pitches, double voices, the parser, bend, stealing the 19th voice, pan, program change, drums and reset. SBTEST's MIDI section detects the MPU-401 through the shim and plays a square lead's A4 in the middle, then panned hard left, then a bass drum; `sbtest.py` checks pitch, the pan, and timing within 25 ms. Passes in EmuMD.
- **Not done:**
  - Not heard on hardware.
  - Core 1's load with all 18 voices playing is unmeasured; SBTEST plays at most four.

## The built-in hardware tests (removed)

For a while v2.0.1 carried SBEXIT, SBTEST and SBYM in the firmware and ran them itself when the SD card held `/SIDEBLASTER/RUNTESTS`, logging every line to `/SIDEBLASTER/TESTLOG.TXT`. That checked the Mega STE and the TT with no floppy or serial cable, and they came out again once both passed. How to check by hand now is under "Checking MD/SideBlaster on hardware". To bring them back, start from commit `cdb89ee`. What they taught, for anything that runs at boot or sends from the ST:

- **Don't run a program from CA_INIT.** TOS 2.06 gives every program the top of the boot stack (`$3DE8`) as its supervisor stack, so the program's interrupts overwrite the frames that called CA_INIT, and returning there bombs (3 bombs on the Mega STE). TOS 1.04 and 1.62 put their tops just as close (`$378A`, `$37CA`). EmuTOS gives a program a stack below its caller's, so EmuMD's default never shows it. What worked: point `exec_os` (`$4FE`) at a loader, which TOS starts after AUTO as its shell, in a process of its own, and have it start the real shell (Pexec 5 with `p_tbase` = the old `exec_os`, then Pexec 4) when it's done.
- **Look at the final screenshot** before trusting a boot-time change, not just the console. Bombs on the screen didn't show in the PASS lines.
- **A frame from the ST can be dropped without a word.** `tprotocol_parse` starts a frame over when two of its samples are more than 10 ms apart *when it processes them*, so a frame that straddles two core 0 polls is lost. Anything that must arrive needs a number, and resending until the RP echoes it.
- **Send at IPL 7 while the OPL is open.** The resident's hook sends OPL frames from an interrupt, and one landing inside another frame interleaves their ROM3 samples: both are lost.
- Once, the first boot after flashing showed the countdown and went to the desktop without running them; after a power cycle and a reflash they ran. Never explained.

## Orb, an OPL3 demo (`examples/opl3demo/`)

`OPL3DEMO.TOS`, Orb: an original trance track played through `SBLA`, and a sphere of dots that moves to it, in ST low resolution. It lives in `examples/`, the only thing there since the example games moved to atarist-xpad as Xpad games, and builds into `examples/dist/` (`make examples`, which mounts the root since the demo includes `adlib.h`). The release attaches it beside the UF2. `make demo` builds it alone, after generating the music (`tools/compose.py` → `src/song.h`) and the sphere's tables (`tools/tables.py` → `src/tables.h`) on the host. Both generated headers are kept, so the cross-build needs no Python. Not part of the UF2.

- **The music** is 64 bars at 125 BPM in A minor (Am F C G), arranged as intro, build, drop, breakdown, second drop and outro.
  - It's written as notes in `compose.py`, which turns each bar into a register stream; identical bars are stored once.
  - It uses OPL3 rhythm mode for the drums, with a pitch-swept kick. The chords are detuned left and right, the lead has a ping-pong echo and the arpeggio is stereo.
  - `player.c` plays it from the VBL. Each tick, `_hz_200`'s elapsed time is fed through, with `adlibDelay` between writes, so sub-tick timing survives.
  - `tools/songwav.c` renders it on the host through the same dbopl, rate and scaling, to check the level. It doesn't clip.
- **The picture.**
  - Planes 0-2 hold the dots and the text (colour 7, on lines the dots never reach). Plane 3 holds a dithered glow.
  - Timer B changes colours 0 and 8 every four lines for the gradients. The VBL flips screens, sets the palette and ticks the music. Three screens rotate.
- **The sphere** is 16 rings of 36 points, with 64 grains of dust around it.
  - Spinning about its axis only renumbers points along their ring, so `tables.py` stores 8 substeps of every ring, tilted and in perspective, and a frame picks one.
  - Three surface waves, fixed to the body, come from table look-ups (no multiplies). A wave's amplitude and phase change each frame by copying a row.
  - A point costs about 180 cycles (`draw.S`).
- **What moves it:** the `SBLA` levels, mapped through ranges measured from this music (`ORBLV.PRG`, built with `-DLEVELS`, prints them).
  - The bass drives the radius and the big waves, the mids the middle wave, and the treble the ripples and the dust.
  - The beat drives the flash, and the channel envelopes drive the 18 meters.
- **Where it is heard:** the DMA where there is one (`adlib_open_as(ADLIB_OUT_DMA, 0)`); on a plain ST, which has none, the OPL3 as an 8 kHz sample stream through the YM (`ADLIB_OUT_STREAM`), not the notes. The stream costs about 28% of an 8 MHz ST, so Orb draws fewer frames there.
- **Speed in EmuMD:** about 26 frames a second on an 8 MHz STE (two VBLs a frame), and 33 on a Mega STE (two frames in three VBLs).
  - On a Mega STE, Orb sets 16 MHz and the cache (`$FFFF8E21` = 3) and puts it back on exit. TOS left it at 8 MHz, as fast as an STE.
  - SBTEST passes on a TT under TOS 3.06 too.
- **On a TT, it's responsive, as STDL means it:** one binary that asks for more where the machine has it.
  - It uses TT Low's 256 colours, with each of 240 rows shown on two of the 480 lines, so pixels are square. The mode is set with `Setscreen(page, page, 7)`, as STDL does.
  - The dots are drawn as on an ST, into a shadow with an ST screen's layout, through the same `draw.S` and table formats. The y scale is square instead of 1.2. `tt_copy` puts the shadow's three dot planes onto the page, each row on two lines.
  - **Why a shadow:** TT Low's 320-byte lines would put the sphere's rows past the ±32 KB that a word index reaches.
  - Planes 3-7 hold a static background of 32 levels, drawn once with an ordered dither, so there's no raster and no Timer B. The glow is eased in 1/256ths of its radius; in 17 steps it showed rings.
  - The palette is the 32 background levels times the 7 dot colours, written whole by the VBL into `$FF8400` (plain 4-bit RGB, not the STE's rotated bits). The TT's own 256 colours are saved and put back.
  - The text uses the 8x16 system font on the page's own lines.
  - Three pages of 150 KB come from ST RAM (`Mxalloc` mode 0). EmuMD's TT needs `-- --memsize 4`.
  - It redraws every frame on Hatari's TT. STDL measured a real TT at 2.3-3.9 times slower than Hatari's on copies into ST RAM, so expect less there.
  - A Falcon still gets ST Low.
  - All per-frame arithmetic is in tables built at start-up. libgcc's 32-bit divides were costing an eighth of the machine.
  - The next frame starts as soon as its screen has left the display (`vbl_flipped`).
- **Lessons.**
  - Assembly called from C must keep d2-d7/a2-a6: `erase_points` and `copy_wave` both clobbered a2 at first, and main's pointers went with them.
  - User mode can't read system variables: the VBL copies `_hz_200` into `lastHz` for main.
  - An MFP interrupt held off by the resident's hook (a big frame sent inside Timer C) can lose a Timer B band, so nothing that has to stay put lives in a raster colour.
- **Profiling:** Hatari's profiler on a running EmuMD.
  1. `--parse` a file holding `b ($4ba).l > N :once :trace :file start.ini`, where `start.ini` turns `profile on` and sets a later breakpoint whose file runs `profile cycles 80`. Breakpoints need `:trace`, or Hatari waits at its debugger prompt, and absolute paths.
  2. `dist/OPL3DEMO.map` maps the addresses: a runtime address is the text start plus (map − `$E4`).

## Checking MD/SideBlaster on hardware

The hardware here is a Mega STE and a TT. Both have DMA sound, so DMAEMU.PRG stands aside on them, and the plain-ST paths (DMAEMU, the OPL's notes and stream) are tested in Hatari and EmuMD only. Before a release that touches the sound or the pads, do each step on both machines. Use a debug UF2 (`SKIP_VERSION_BUMP=1 ./build.sh pico_w debug <uuid>`), with the probe on the UART at 115,200 baud. Watch it throughout for `sound: closed` (a dropped stream).

1. **Boot and pads.**
   - The terminal appears, in mono too on a mono monitor.
   - A pad pairs, and the countdown leaves for the desktop.
   - XPADVIEW (atarist-xpad) shows its inputs, and rumble works.
   - Pair every pad there is and power-cycle. The terminal must still appear, and the pads must reconnect without pairing again. Then `R`, pair them again, and power-cycle once more (the link-key risk under "Multiple pads").
2. **SBTEST**, first thing after power-on: every line PASS, `bad frames` 0, `late writes` under 4, and `sessions` 2 (its child's and its own; it counts from power-on, so later runs read more). Note core 1's peak (per mille) and its slowest render (samples a ms; the DMA needs 25). On a Mega STE, run it again at 16 MHz with the cache on, set in the control panel. Rename `SBTEST.LOG` first, or the second run replaces it.
3. **Orb** (`OPL3DEMO.TOS`) plays the whole song cleanly; on a Mega STE it sets 16 MHz and the cache itself. Then ORBLV: `late` 0, `bad` 0, `opens` 1.
4. **A game, with pads and the OPL together.**
   - Keen (Omnispeak): its FM music plays through the DMA while the pad moves, jumps and fires, carries on through the sound effects, and nothing is left playing at the desktop.
   - Simon: `SIMON.LOG` says the music is on MD/SideBlaster's OPL, in the DMA's mix, and it plays under the speech.
5. Optional: SBYM, on a Mega STE at 8 MHz with the cache off, and on the TT. It is meant for a plain ST, which neither is, but the notes and the 8 kHz stream should both be heard.

If anything fails, keep the UART log and a photo of the screen.

**Last passed on 2026-12-15, every step on both machines**, with SBTEST from `58b14c8` and the firmware from `0ddadec`. Two pads paired and survived both power cycles. Keen played with the pad over its FM music, and Simon's music on the OPL sounds right under its speech.

| SBTEST | core 1 peak | slowest render | late | bad |
| --- | --- | --- | --- | --- |
| Mega STE, 8 MHz | 599 per mille | 41 samples a ms | 0 | 0 |
| Mega STE, 16 MHz, cache on | 599 | 41 | 0 | 0 |
| TT | 469 | 53 | 0 | 0 |

## Not done yet

Planned, and not started. These came from the milestones file that tracked MD/SideBlaster up to v2.0.0.

- **DMA sound on a plain ST, played by the Multi-device.** DMAEMU.PRG (above) already makes a plain ST look as if it has an STE's DMA sound, but the 68000 does the replay, at 31-36% of an 8 MHz ST. A `backend_md` in place of `backend_sw.c` would hand the work to the RP:
  - **The RP's part:** the DMA stream's resampling, the downmix, Microwire, and the mix with the OPL.
  - **The ST's part:** DMAEMU's Timer D interrupt exchanges what it has consumed and the YM values with the RP through ROM3 and ROM4, pipelined.
  - **The goal:** cut DMAEMU's CPU cost, and play a program's DMA sound and the OPL together on a plain ST, through the YM.
  - **Timer D:** DMAEMU's replay takes it now, and with it the serial port while it plays. The OPL's stream moved to Timer A so that the serial port and COMpad keep working, so weigh that before building on Timer D.
  - **Testing:** in Hatari or EmuMD as a plain ST only.
- **DMAEMU on real software:** GEM sample players, STE tracker replays, MiNT and MagiC. See "Real software" under the DMA sound emulator.
- **MIDI for ST MIDI software:** hooks on BIOS `Bconout(3)` and XBIOS `Midiws`, so programs that send MIDI through TOS play through the cartridge; programs that write the MIDI ACIA directly bypass them, as with `joyvec`. Not started; see "MD/SideBlaster MIDI".
- **A higher clock, if a program needs more of core 1** than the 1.6 to 2.1 times headroom measured above. The RP2040 has one clock, so this speeds up the whole chip. MD/Speccy and MD/DOOM run at 400 MHz, and their three changes all apply here:
  1. **Voltage before clock.** Set 1.30 V (`VREG_VOLTAGE_1_30`) **before** the clock, then allow 10 ms to settle. `main.c` sets the clock first, which is safe only at the default 1.10 V.
  2. **Bus timing.** Make `SAMPLE_DIV_FREQ` (in `constants.h`, now `1.f`) the clock divided by 225 MHz, so the cartridge bus PIO programs keep their timing.
  3. **Flash speed.** Set `PICO_FLASH_SPI_CLKDIV=4`, for both the firmware and `bs2_default`.

  **Neither of them runs the CYW43.** Its PIO SPI link is clocked from the system clock through a divider of 2, so at 400 MHz it would run 78% faster than now: set `CYW43_PIO_CLOCK_DIV_INT=4`. Then check that the terminal appears, that pads pair and reconnect after a power cycle, and that the joystick and rumble work. EmuMD has no clock. Short of that: fewer channels for games that use few, or emu8950 back for OPL2-only programs (in git history at `81691c8`).
- **Smaller options:**
  - **Latency** is about 143 ms. It could shrink with a smaller DMA buffer (now 82 ms), if the hook proves steady enough on hardware.
  - **Two YM channels for a stream**, as md-doom's table does, would save about 24 cycles a sample (about 3% at 8 kHz), for coarser steps.
  - **Orb on faster machines:** more points on a Mega STE or TT, which have the time for them.
- **Upstream, atarist-xpad's cookie jar.** `src/xpad_provider.c` treats the jar terminator's value as the free entries, and decrements it on every publish. Atari defines it as the jar's total size, as DMAEMU's `jar.c` has it. Reported, not changed there.

## Troubleshooting

| Symptom | Fix / cause |
| --- | --- |
| `the input device is not a TTY` from `stcmd` | Run from a PTY, or `export STCMD_NO_TTY=1` before invoking `stcmd` directly. |
| `arm-none-eabi-gcc not found` | `PICO_TOOLCHAIN_PATH` is wrong — point it at the toolchain `bin` dir. |
| Missing `CHARACTER_GAP_MS` build error | Re-add `#define CHARACTER_GAP_MS 700` to `rp/src/include/blink.h`. |
| `ERROR: cartridge code is N bytes; limit is 8192` | m68k cartridge > 8 KB. Trim `main.s`/includes or move data into APP_BUFFERS / SHARED_VARIABLES instead of the cartridge image. |
| `firmware.py` fails / build exits 6 | Trimmed cartridge image is odd-length. Pad `userfw.s` (trailing `dc.w $FFFF` outside the copied block) so it stays even. |
| Final steps fail copying UF2 | Upstream compile failed — scroll back to the first error. |
| ST shows garbage but commands work | `target_firmware.h` is stale — `stcmd make` likely failed silently. Confirm `target/atarist/dist/BOOT.BIN` timestamp matches the rest of `dist/`. |
| Release build is noisy on UART | The CMake `if(NOT _DEBUG)` silent-release bug — see Build gotchas. |
| Clean desktop, no terminal | Three causes — see "No terminal on boot" above (mouse-flood / served-too-late / serving-path layout). |
| `No Keystroke:` logs | `commemul_init()` not called at startup. |

## Editing guardrails

- **Never modify** `pico-sdk/`, `pico-extras/`, or `fatfs-sdk/` — pinned submodules, re-pinned every build. Change FatFs config via `rp/src/ff/ffconf.h` (project-owned override; the include path makes it win).
- Don't touch `main.c` for feature work — start in `emul.c`. (Early-boot recovery hatches are the only exception; keep them single-sample.)
- Match the existing C style (`.clang-format`, `.clang-tidy`, wired via CMake when the binaries are on `PATH`).
- Keep the pre-`init_romemul` path lean; don't add blocking work (busy-waits, heavy UART) ahead of serving.
- New files, and files changed heavily, start with `Copyright (C) 2026 Neil Rackett` and `SPDX-License-Identifier: GPL-3.0-or-later`. `blaster.h` and `adlib.h` are the exception, BSD-2-Clause (see the OPL3 section).

## Working style

Bias toward caution over speed. For trivial tasks, use judgment.

1. **Think before coding** — state assumptions; if multiple interpretations exist, present them; if a simpler approach exists, say so; if something's unclear, stop and ask.
2. **Simplicity first** — minimum code that solves the problem, nothing speculative. No abstractions for single-use code (the ETV bug is a live reminder: a single-use helper broke serving where an inline store did not). No unrequested flexibility, no error handling for impossible scenarios. If 200 lines could be 50, rewrite.
3. **Surgical changes** — touch only what you must; don't "improve" adjacent code/formatting; match existing style; mention unrelated dead code rather than deleting it; remove only what your change orphans. Every changed line should trace to the request.
4. **Goal-driven execution** — define success criteria and loop until verified. "Verified" here means: `make -C rp/test test` passes, the build succeeds, it boots on hardware, and the behaviour is confirmed over the serial console. State a brief plan with a verification check per step for multi-step work.
5. **No AI attribution** — never add AI-tool attribution to commits, PRs, code comments, docs, or any artifact. No `Co-Authored-By: Claude …`, no "Generated with Claude Code / ChatGPT", no "AI-assisted" notes. Write everything as the human author.

Keep this file current as the process evolves so every agent starts with the latest tribal knowledge.
