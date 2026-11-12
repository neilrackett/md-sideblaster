/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: bus.c
 * Description: The decoder's memory access on the ST: the register
 * model inside the DMA sound window, plain memory everywhere else.
 */

#include "decode.h"
#include "dmaregs.h"

static int inWindow(uint32_t addr) {
  return addr >= DMA_FIRST && addr <= DMA_LAST;
}

uint32_t bus_read(uint32_t addr, unsigned size) {
  addr &= 0xFFFFFF;
  if (inWindow(addr)) return dmaregs_read(addr, size);
  if (size == 1) return *(volatile uint8_t *)addr;
  if (size == 2) return *(volatile uint16_t *)addr;
  return *(volatile uint32_t *)addr;
}

void bus_write(uint32_t addr, unsigned size, uint32_t val) {
  addr &= 0xFFFFFF;
  if (inWindow(addr)) {
    dmaregs_write(addr, size, val);
  } else if (size == 1) {
    *(volatile uint8_t *)addr = (uint8_t)val;
  } else if (size == 2) {
    *(volatile uint16_t *)addr = (uint16_t)val;
  } else {
    *(volatile uint32_t *)addr = val;
  }
}
