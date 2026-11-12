/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: backend.h
 * Description: What a sound backend provides to the DMA emulator.
 *
 * The control plane is C and is called by the register model with the
 * IPL at 7. The data plane is not a function at all: it is a pair of asm
 * macros, BACKEND_FEED and BACKEND_FETCH, that each backend supplies in
 * its own .inc and replay.S includes, so the 6 kHz path pays for no
 * call. BACKEND_FEED takes this tick's sample in d0; BACKEND_FETCH
 * writes the YM. The software backend does both in one go; a pipelined
 * backend writes what it fetched for the previous tick.
 *
 * Which backend is built is chosen in the Makefile, at link time.
 */

#ifndef BACKEND_H
#define BACKEND_H

#include <stdint.h>

/* Install-time setup, from supervisor mode. tddr is the Timer D data
 * for the serial port's baud rate, for a backend that borrows Timer D. */
void backend_init(uint8_t tddr);

/* Playback starts: take Timer D and the YM. */
void backend_start(void);

/* Playback stops: give them back. Also called from the Timer D ISR. */
void backend_stop(void);

/* The mode register: bits 0-1 rate, bit 7 mono. */
void backend_setMode(uint8_t mode);

/* An LMC1992 command: bits 8-6 command, 5-0 value. */
void backend_microwire(uint16_t cmd);

/* OPL2 register write and status read. */
void backend_adlibWrite(uint8_t reg, uint8_t val);
uint8_t backend_adlibStatus(void);

#endif /* BACKEND_H */
