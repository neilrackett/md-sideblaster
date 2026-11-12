/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: dmaregs.h
 * Description: The STE DMA sound registers, modelled in memory.
 */

#ifndef DMAREGS_H
#define DMAREGS_H

#include <stdint.h>

/* An access that lies wholly inside DMA_FIRST..DMA_LAST. Sizes are 1, 2
 * or 4 bytes; values are big-endian, as the 68000 sees them. */
uint32_t dmaregs_read(uint32_t addr, unsigned size);
void dmaregs_write(uint32_t addr, unsigned size, uint32_t val);

/* Called by the Timer D ISR when the play position reaches the frame
 * end: loop or stop, and count the event for Timer A. */
void dmaregs_frameEnd(void);

/* Back to power-on state. For the host tests. */
void dmaregs_reset(void);

#endif /* DMAREGS_H */
