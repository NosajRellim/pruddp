/*
 * pruddp - test patterns for checking wiring without a DDP sender.
 * SPDX-License-Identifier: MIT
 */
#include "patterns.h"

#include <string.h>
#include <strings.h>

static const char *const names[] = {
	"rainbow", "chase", "white", "red", "green", "blue", "off", NULL
};

int pattern_valid(const char *name)
{
	for (int i = 0; names[i]; i++)
		if (strcasecmp(name, names[i]) == 0)
			return 1;
	return 0;
}

/* colour wheel, h = 0..255 */
static void wheel(uint8_t h, uint8_t *r, uint8_t *g, uint8_t *b)
{
	unsigned x = h;
	if (x < 85) {
		*r = (uint8_t)(255 - x * 3); *g = (uint8_t)(x * 3); *b = 0;
	} else if (x < 170) {
		x -= 85;
		*r = 0; *g = (uint8_t)(255 - x * 3); *b = (uint8_t)(x * 3);
	} else {
		x -= 170;
		*r = (uint8_t)(x * 3); *g = 0; *b = (uint8_t)(255 - x * 3);
	}
}

void pattern_render(const char *name, const config_t *c, uint8_t *rgb, unsigned t)
{
	memset(rgb, 0, (size_t)c->total_pixels * 3);
	for (int s = 0; s < c->nout; s++) {
		const output_cfg_t *o = &c->out[s];
		for (int i = 0; i < o->pixels; i++) {
			uint8_t *p = rgb + (size_t)(o->start + i) * 3;
			if (strcasecmp(name, "rainbow") == 0) {
				wheel((uint8_t)((i * 256 / o->pixels + t * 2) & 0xff), &p[0], &p[1], &p[2]);
			} else if (strcasecmp(name, "chase") == 0) {
				if ((unsigned)i == t % (unsigned)o->pixels)
					p[0] = p[1] = p[2] = 255;
			} else if (strcasecmp(name, "white") == 0) {
				p[0] = p[1] = p[2] = 255;
			} else if (strcasecmp(name, "red") == 0) {
				p[0] = 255;
			} else if (strcasecmp(name, "green") == 0) {
				p[1] = 255;
			} else if (strcasecmp(name, "blue") == 0) {
				p[2] = 255;
			}
		}
	}
}
