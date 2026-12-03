/*
 * pruddp - RGB frame to PRU frame words.
 * SPDX-License-Identifier: MIT
 */
#include "frame.h"

static uint8_t scale(uint8_t v, int brightness)
{
	if (brightness >= 100)
		return v;
	if (brightness <= 0)
		return 0;
	return (uint8_t)(((unsigned)v * (unsigned)brightness + 50u) / 100u);
}

uint32_t frame_pack(const char *order, uint8_t r, uint8_t g, uint8_t b, int brightness)
{
	uint32_t w = 0;

	for (int i = 0; i < 3; i++) {
		uint8_t v = order[i] == 'R' ? r : order[i] == 'G' ? g : b;
		w = (w << 8) | scale(v, brightness);
	}
	return w;
}

size_t frame_build(const config_t *c, const uint8_t *rgb, uint32_t *words)
{
	size_t k = 0;

	for (int i = 0; i < c->max_pixels; i++) {
		for (int s = 0; s < c->nout; s++) {
			const output_cfg_t *o = &c->out[s];
			uint32_t w = 0;
			if (i < o->pixels) {
				const uint8_t *p = rgb + (size_t)(o->start + i) * 3;
				w = frame_pack(o->order, p[0], p[1], p[2], c->brightness);
			}
			words[k++] = w;
		}
	}
	return k;
}
