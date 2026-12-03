/* SPDX-License-Identifier: MIT */
#ifndef PRUDDP_PATTERNS_H
#define PRUDDP_PATTERNS_H

#include <stdint.h>

#include "config.h"

/* 1 if the pattern name is known */
int pattern_valid(const char *name);
/* Fill rgb (total_pixels * 3 bytes) with frame t of the pattern. */
void pattern_render(const char *name, const config_t *c, uint8_t *rgb, unsigned t);

#endif
