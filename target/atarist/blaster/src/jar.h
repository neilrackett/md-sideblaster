/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: jar.h
 * Description: Cookie jar access. Supervisor mode only.
 */

#ifndef JAR_H
#define JAR_H

#include <stdint.h>

/* The cookie's value, or NULL if there is no such cookie (or no jar). */
uint32_t *jar_find(uint32_t id);

/* Add a cookie, making or enlarging the jar if need be. 0 on failure. */
int jar_add(uint32_t id, uint32_t value);

#endif /* JAR_H */
