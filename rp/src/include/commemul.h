/**
 * File: commemul.h
 * Author: Diego Parrilla Santamaría
 * Date: March 2026
 * Copyright: 2026 - GOODDATA LABS SL
 * Description: ROM3 communication emulator backed by a DMA ring buffer.
 */

#ifndef COMMEMUL_H
#define COMMEMUL_H

#include <inttypes.h>
#include <stdbool.h>

#include "pico/stdlib.h"

typedef void (*CommEmulSampleCallback)(uint16_t sample);

// Returns 0 on success, < 0 on failure (PIO program load failed). The
// PIO state-machine and DMA-channel claims call the SDK's "panic on
// exhaustion" variants, so those paths abort the whole boot rather
// than returning here.
int commemul_init(void);
void __not_in_flash_func(commemul_poll)(CommEmulSampleCallback callback);

// A second reader of the same ring, with its own position: the ring is
// written by DMA and never consumed, so any number of readers can follow
// it. commemul_writeIndex() is where a new reader starts, to skip what
// came before it.
uint32_t commemul_writeIndex(void);
void __not_in_flash_func(commemul_pollFrom)(uint32_t *readIdx,
                                            CommEmulSampleCallback callback);

#endif  // COMMEMUL_H
