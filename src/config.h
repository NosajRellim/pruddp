/* SPDX-License-Identifier: MIT */
#ifndef PRUDDP_CONFIG_H
#define PRUDDP_CONFIG_H

#include "../firmware/shared.h"

typedef struct {
	char pin[8];
	int  r30_bit;
	int  hdmi_audio;
	int  pixels;
	char order[4];   /* wire order of the colour bytes, e.g. "GRB" */
	int  start;      /* first pixel of this output in the DDP pixel stream */
} output_cfg_t;

typedef struct {
	output_cfg_t out[MAX_SLOTS];
	int  nout;
	int  total_pixels;   /* sum over outputs = DDP device size */
	int  max_pixels;     /* longest output = frame rows */
	int  ddp_port;
	int  brightness;     /* percent, 0..100 */
	int  t0h_ns, t1h_ns, bit_ns, reset_us;
	int  idle_timeout;   /* seconds without data before blanking; 0 = never */
	char test[16];       /* test pattern instead of DDP, "" = off */
} config_t;

void config_defaults(config_t *c);
/* Parse one "key = value" line. Returns 0, or -1 with *err set. */
int  config_line(config_t *c, const char *line, const char **err);
/* Read a file. Returns 0, or -1 after printing errors with line numbers. */
int  config_load(config_t *c, const char *path);
/* Check the whole configuration. Returns 0, or -1 with *err set. */
int  config_finish(config_t *c, const char **err);
/* Timing preset by name (ws2812, sk6812, ws2811-400k). Returns 0 or -1. */
int  config_timing_preset(config_t *c, const char *name);

#endif
