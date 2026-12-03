/* SPDX-License-Identifier: MIT */
#ifndef PRUDDP_FRAME_H
#define PRUDDP_FRAME_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"

/* One pixel as a 24-bit PRU word in the strip's wire order, scaled by
 * brightness (percent). The first colour in 'order' is sent first. */
uint32_t frame_pack(const char *order, uint8_t r, uint8_t g, uint8_t b, int brightness);

/* Convert the RGB buffer (all outputs back to back, in config order) into
 * PRU frame words: row = pixel index, column = output. Outputs shorter than
 * the longest get zeros at the end. 'words' holds max_pixels * nout words.
 * Returns the number of words written. */
size_t frame_build(const config_t *c, const uint8_t *rgb, uint32_t *words);

#endif
