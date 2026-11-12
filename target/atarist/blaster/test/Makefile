# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Host tests for the DMA sound emulator's bus error decoder and register
# model. Need nothing but a C compiler: decode.c and dmaregs.c touch the
# ST only through bus_read/bus_write, the backend and blaster_mfp, which
# the test supplies.

CC      = cc
CFLAGS  = -Wall -Wextra -Werror -std=c11 -I ../src
BUILD   = build

.PHONY: test clean
test: | $(BUILD)
	$(CC) $(CFLAGS) decode_test.c ../src/decode.c ../src/dmaregs.c \
		-o $(BUILD)/decode_test
	@$(BUILD)/decode_test

$(BUILD):
	@mkdir -p $(BUILD)

clean:
	@rm -rf $(BUILD)
