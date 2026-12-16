# SPDX-License-Identifier: GPL-3.0-or-later
# Host tests for the Xpad block writer, the rumble decisions and
# MD/SideBlaster's stream timing and levels, its OPL-to-YM conversion
# (through dbopl, built without its warnings, as the RP has it) and its
# MIDI on the OPL3. Need nothing but a C
# compiler: stub/ stands in for the Pico SDK headers xpadstate.c pulls
# in, and rumble.h and sbstream.c have none.
CC      = cc
# xpad.h comes from the submodule at the repository root, not a copy in
# this tree, so a bump cannot leave the two disagreeing about the layout.
XPAD    = ../../xpad/src
CFLAGS  = -Wall -Wextra -Werror -std=c11 -I stub -I ../src -I ../src/include -I $(XPAD)
BUILD   = build

.PHONY: test clean
test: | $(BUILD)
	$(CC) $(CFLAGS) xpadstate_test.c -o $(BUILD)/xpadstate_test
	@$(BUILD)/xpadstate_test
	$(CC) $(CFLAGS) rumble_test.c -o $(BUILD)/rumble_test
	@$(BUILD)/rumble_test
	$(CC) $(CFLAGS) sbstream_test.c ../src/sbstream.c -o $(BUILD)/sbstream_test
	@$(BUILD)/sbstream_test
	$(CC) -O2 -w -I ../src/opl -c ../src/opl/dbopl.c -o $(BUILD)/dbopl.o
	$(CC) $(CFLAGS) ymconv_test.c ../src/ymconv.c $(BUILD)/dbopl.o -lm -o $(BUILD)/ymconv_test
	@$(BUILD)/ymconv_test
	$(CC) $(CFLAGS) oplmidi_test.c ../src/oplmidi.c -lm -o $(BUILD)/oplmidi_test
	@$(BUILD)/oplmidi_test

$(BUILD):
	@mkdir -p $(BUILD)

clean:
	@rm -rf $(BUILD)
