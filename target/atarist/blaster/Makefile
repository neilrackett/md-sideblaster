# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later
#
# MD/SideBlaster DMA sound emulator: the resident program and its test.
# Runs inside atarist-toolkit-docker, from the repository root's
# "make blaster", which mounts the root so version.txt is visible:
#
#   STCMD_NO_TTY=1 ST_WORKING_FOLDER=$PWD stcmd make -C target/atarist/blaster
#
# Host-side tests are in test/ and need only cc.

VERSION     := $(shell cat ../../../version.txt)

CC          = m68k-atari-mint-gcc
WARNINGS    = -Wall -Wextra -Werror
CFLAGS      = $(WARNINGS) -O2 -fomit-frame-pointer -m68000 -Isrc \
              -DVERSION=\"$(VERSION)\" -DBACKEND_SW

# libcmini rather than mintlib, as atarist-xpad's resident drivers do: a
# TSR keeps every byte it links. crt0.o goes first because TOS starts a
# program at the first byte of its text. The symbol table is kept, in the
# DRI format Hatari's debugger reads, so blaster_log and friends can be
# found by name.
CMINI       = /freemint/libcmini
CMINIPRE    = -nostdlib -I$(CMINI)/include $(CMINI)/lib/crt0.o
CMINIPOST   = -L$(CMINI)/lib -lcmini -lgcc -Wl,--traditional-format

SRC         = src
TEST        = test
DIST        = dist

TSR_SRC     = $(SRC)/main.c $(SRC)/jar.c $(SRC)/decode.c $(SRC)/dmaregs.c \
              $(SRC)/bus.c $(SRC)/backend_sw.c $(SRC)/buserr.S \
              $(SRC)/replay.S $(SRC)/reset.S
TSR_DEP     = $(TSR_SRC) $(wildcard $(SRC)/*.h) $(SRC)/backend_sw.inc

TEST_SRC    = $(TEST)/dmatest.c $(TEST)/dmatest_s.S
TEST_DEP    = $(TEST_SRC) $(SRC)/blaster.h

.PHONY: all clean
all: $(DIST)/BLASTER.PRG $(DIST)/DMATEST.PRG $(DIST)/SNDCLR.PRG $(DIST)/SBTEST.PRG \
     $(DIST)/SBEXIT.PRG $(DIST)/SBYM.PRG

$(DIST)/BLASTER.PRG: $(TSR_DEP) | $(DIST)
	$(CC) $(CFLAGS) $(CMINIPRE) $(TSR_SRC) $(CMINIPOST) -o $@

$(DIST)/DMATEST.PRG: $(TEST_DEP) | $(DIST)
	$(CC) $(CFLAGS) $(CMINIPRE) $(TEST_SRC) $(CMINIPOST) -o $@

# Test helper: hides an STE's DMA sound from _SND, so the probe is tested
$(DIST)/SNDCLR.PRG: $(TEST)/sndclr.c | $(DIST)
	$(CC) $(CFLAGS) $(CMINIPRE) $(TEST)/sndclr.c $(CMINIPOST) -o $@

# The Multi-device's OPL3, from the ST (emu/sbtest.sh plays them in EmuMD)
SB_DEP = $(TEST)/sbtest.h $(SRC)/blaster.h ../../../rp/src/include/sound.h \
         ../../../rp/src/include/selftest.h
$(DIST)/SBTEST.PRG: $(TEST)/sbtest.c $(SB_DEP) | $(DIST)
	$(CC) $(CFLAGS) $(CMINIPRE) $(TEST)/sbtest.c $(CMINIPOST) -o $@

$(DIST)/SBEXIT.PRG: $(TEST)/sbexit.c $(SRC)/blaster.h | $(DIST)
	$(CC) $(CFLAGS) $(CMINIPRE) $(TEST)/sbexit.c $(CMINIPOST) -o $@

# and on a plain ST, through the YM (emu/sbymtest.sh)
$(DIST)/SBYM.PRG: $(TEST)/sbym.c $(SB_DEP) | $(DIST)
	$(CC) $(CFLAGS) $(CMINIPRE) $(TEST)/sbym.c $(CMINIPOST) -o $@

# The same tests stripped, for the firmware to carry and run itself
# (rp/src/include/selftest.h): tools/selftest_blob.py makes them a header.
SELFTEST = $(DIST)/selftest
.PHONY: selftest
selftest: $(SELFTEST)/SBEXIT.PRG $(SELFTEST)/SBTEST.PRG $(SELFTEST)/SBYM.PRG

$(SELFTEST)/SBEXIT.PRG: $(TEST)/sbexit.c $(SB_DEP) | $(SELFTEST)
	$(CC) $(CFLAGS) -s $(CMINIPRE) $(TEST)/sbexit.c $(CMINIPOST) -o $@

$(SELFTEST)/SBTEST.PRG: $(TEST)/sbtest.c $(SB_DEP) | $(SELFTEST)
	$(CC) $(CFLAGS) -s $(CMINIPRE) $(TEST)/sbtest.c $(CMINIPOST) -o $@

$(SELFTEST)/SBYM.PRG: $(TEST)/sbym.c $(SB_DEP) | $(SELFTEST)
	$(CC) $(CFLAGS) -s $(CMINIPRE) $(TEST)/sbym.c $(CMINIPOST) -o $@

$(SELFTEST):
	mkdir -p $(SELFTEST)

$(DIST):
	mkdir -p $(DIST)

clean:
	rm -rf $(DIST)
