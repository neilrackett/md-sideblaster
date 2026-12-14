/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: decode.h
 * Description: Emulate an instruction that bus-errored in the DMA sound
 * register window.
 */

#ifndef DECODE_H
#define DECODE_H

#include <stdint.h>

#include "blaster_emu.h"

/* The registers buserr.S saves with movem.l d0-d7/a0-a6, followed by the
 * 68000's group 0 frame, exactly as they lie on the stack. On the 68000
 * a long needs only 2-byte alignment, which is what puts addr at 62. */
struct berr_ctx {
  uint32_t d[8];
  uint32_t a[7];
  uint16_t ssw;  /* bits 4-0: R/W, I/N, FC2-0 */
  uint32_t addr; /* access address */
  uint16_t ir;   /* instruction register */
  uint16_t sr;   /* status register at the fault */
  uint32_t pc;   /* stacked program counter */
};

#ifdef __m68k__
BLASTER_ASSERT(BLASTER_OFFSETOF(struct berr_ctx, ssw) == 60, ctx_ssw);
BLASTER_ASSERT(BLASTER_OFFSETOF(struct berr_ctx, addr) == 62, ctx_addr);
BLASTER_ASSERT(BLASTER_OFFSETOF(struct berr_ctx, pc) == 70, ctx_pc);
BLASTER_ASSERT(sizeof(struct berr_ctx) == 74, ctx_size);
#endif

/* Emulate the faulting instruction against the register model. sp is
 * A7 as it was at the fault (the supervisor stack, above the frame).
 * Returns 0 when emulated, with registers, CCR and PC updated in ctx;
 * anything else means "chain to the previous handler", with ctx left
 * as it was. */
int decode_fault(struct berr_ctx *ctx, uint32_t sp);

/* Memory and register access for the decoder. In the window these go to
 * the register model; elsewhere to memory. Sizes are 1, 2 or 4 bytes,
 * big-endian. The host tests provide their own. */
uint32_t bus_read(uint32_t addr, unsigned size);
void bus_write(uint32_t addr, unsigned size, uint32_t val);

#endif /* DECODE_H */
