# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later
#
# make emu, included from the Makefile. It lives here rather than there so
# that changing it is an emulator-only change, which CI does not build or
# release (paths-ignore in .github/workflows).

## Build MD/SideBlaster for this computer and run it in Hatari with EmuMD,
## controllers played from PADS (default emu/pads.txt). TOS= a TOS image
## (default: EmuMD's EmuTOS); EMUMD= another EmuMD checkout.
EMUMD ?= emu/emumd
PADS ?= emu/pads.txt
.PHONY: emu
emu:
	$(EMUMD)/tools/mdfw run $(if $(TOS),--tos "$(TOS)") -O pads=$(abspath $(PADS))

## Test it there, headless: four slots, a second pad, rumble out and back
## (emu/test.sh).
.PHONY: emu-test
emu-test:
	MDFW=$(EMUMD)/tools/mdfw emu/test.sh

## MD/SideBlaster's OPL3 from the ST, headless: detection, timed writes,
## stereo, drums, levels, a program ending without closing; the sound
## recorded and checked (emu/sbtest.sh, emu/sbtest.py).
.PHONY: emu-sbtest
emu-sbtest:
	MDFW=$(EMUMD)/tools/mdfw emu/sbtest.sh

## And on a plain ST, through the YM: adlibOpenAs, the OPL's notes, an
## 8 kHz stream, and what each costs the CPU (emu/sbymtest.sh,
## emu/sbymtest.py). TOS= a TOS image, e.g. 1.04 for an ST with no jar.
.PHONY: emu-sbymtest
emu-sbymtest:
	MDFW=$(EMUMD)/tools/mdfw $(if $(TOS),TOS="$(abspath $(TOS))") emu/sbymtest.sh
