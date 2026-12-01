# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Orb, MD/SideBlaster's OPL3 demo. Runs inside atarist-toolkit-docker,
# with the repository root mounted (it includes the API's header from
# target/atarist/blaster), from the root's "make demo" or "make examples":
#
#   STCMD_NO_TTY=1 ST_WORKING_FOLDER=$PWD stcmd make -C examples/opl3demo
#
# OPL3DEMO.TOS goes into examples/dist/, with the other examples.
#
# src/song.h and src/tables.h are generated on the host by tools/ (the
# root's "make demo" does it first) and kept, so this needs no Python.

CC          = m68k-atari-mint-gcc
WARNINGS    = -Wall -Wextra -Werror
CFLAGS      = $(WARNINGS) -O2 -fomit-frame-pointer -m68000 -Isrc -std=gnu99

# libcmini, as BLASTER.PRG has it: crt0.o first, TOS starts at the text.
# OPL3DEMO.map says where everything is, for Hatari's profiler.
CMINI       = /freemint/libcmini
CMINIPRE    = -nostdlib -I$(CMINI)/include $(CMINI)/lib/crt0.o
CMINIPOST   = -L$(CMINI)/lib -lcmini -lgcc -Wl,--traditional-format

SRC         = src
DIST        = dist
API         = ../../target/atarist/blaster/src
DEP         = $(wildcard $(SRC)/*.c $(SRC)/*.h $(SRC)/*.S) $(API)/adlib.h \
              $(API)/blaster.h

.PHONY: all clean
all: ../dist/OPL3DEMO.TOS $(DIST)/ORBLV.PRG

../dist/OPL3DEMO.TOS: $(DEP) | $(DIST) ../dist
	$(CC) $(CFLAGS) $(CMINIPRE) $(SRC)/main.c $(SRC)/player.c $(SRC)/draw.S \
	    $(CMINIPOST) -Wl,-Map,$(DIST)/OPL3DEMO.map -o $@

# The music alone, printing the levels: for tuning what moves the sphere
$(DIST)/ORBLV.PRG: $(DEP) | $(DIST)
	$(CC) $(CFLAGS) -DLEVELS $(CMINIPRE) $(SRC)/main.c $(SRC)/player.c \
	    $(SRC)/draw.S $(CMINIPOST) -o $@

$(DIST) ../dist:
	mkdir -p $@

clean:
	rm -rf $(DIST) ../dist/OPL3DEMO.TOS
