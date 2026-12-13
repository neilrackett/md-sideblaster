/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: selftest.h
 * Description: MD/SideBlaster's hardware tests, built into the firmware.
 *
 * While SELFTEST_TRIGGER exists on the SD card, the setup screen counts
 * down to the desktop even with no pad, and on the way out the RP puts the
 * test programs (selftest_images.h: SBEXIT, SBTEST and SBYM) in the
 * cartridge window and sets SELFTEST_FLAG_SLOT. The resident's installer
 * then points exec_os at its loader, which TOS starts after AUTO: it runs
 * SBEXIT, then SBTEST where there is DMA sound or SBYM where there is not,
 * then the desktop. Every line they print also comes back as an APP_TEST_LOG
 * command, which the RP appends to SELFTEST_LOG and, in a debug build,
 * prints to the serial console.
 *
 * Each line carries a number, one more than the last, and the RP echoes
 * the number it has taken in SELFTEST_ACK_SLOT. The ST sends the next line
 * only once its number comes back, since chandler holds one command at a
 * time, and sends a line again if it does not: tprotocol's parser drops a
 * frame whose samples it reads in two polls more than 10 ms apart. A line
 * whose number the RP has already taken is acknowledged, not written.
 *
 * SDK-free: the ST's test programs include it too.
 */

#ifndef SELFTEST_H
#define SELFTEST_H

#define SELFTEST_DIR "/SIDEBLASTER"
#define SELFTEST_TRIGGER SELFTEST_DIR "/RUNTESTS"
#define SELFTEST_LOG SELFTEST_DIR "/TESTLOG.TXT"

/* The images' place in the window: after the OPL's ring (sound.h), up to
 * the framebuffer (chandler.h), which the terminal still shows. */
#define SELFTEST_OFFSET 0x6800u
#define SELFTEST_END 0xC180u

/* Shared-variable slots: 1 to run the tests; the log lines taken. */
#define SELFTEST_FLAG_SLOT 9
#define SELFTEST_ACK_SLOT 10
#define SELFTEST_SHARED_VARIABLES 0x2010u /* chandler.h's, for the ST */

/* A line of the tests' output: the zero token, its number, its length in
 * bytes, then its text, two characters a word. Clear of the OPL's
 * $5852-$585F. */
#define APP_TEST_LOG 0x5860
#define SELFTEST_LINE_MAX 120

#endif /* SELFTEST_H */
