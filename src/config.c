/*
 * pruddp - configuration file.
 * SPDX-License-Identifier: MIT
 *
 * Format: "key = value" lines, '#' starts a comment.
 *   output = <pin> <pixels> [order]     one line per strip, in DDP order
 *   ddp_port = 4048
 *   brightness = 100                    percent
 *   timing = ws2812 | sk6812 | ws2811-400k
 *   t0h_ns / t1h_ns / bit_ns / reset_us custom timing (after 'timing')
 *   idle_timeout = 5                    seconds without data -> blank, 0 = keep
 *   test = off | rainbow | chase | white | red | green | blue
 */
#include "config.h"
#include "pins.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

void config_defaults(config_t *c)
{
	memset(c, 0, sizeof(*c));
	c->ddp_port = 4048;
	c->brightness = 100;
	c->idle_timeout = 5;
	config_timing_preset(c, "ws2812");
}

int config_timing_preset(config_t *c, const char *name)
{
	if (strcasecmp(name, "ws2812") == 0 || strcasecmp(name, "ws2812b") == 0 ||
	    strcasecmp(name, "neopixel") == 0) {
		/* inside both the WS2812B and SK6812 tolerances */
		c->t0h_ns = 350; c->t1h_ns = 700; c->bit_ns = 1250; c->reset_us = 300;
	} else if (strcasecmp(name, "sk6812") == 0) {
		c->t0h_ns = 300; c->t1h_ns = 600; c->bit_ns = 1250; c->reset_us = 80;
	} else if (strcasecmp(name, "ws2811-400k") == 0) {
		c->t0h_ns = 500; c->t1h_ns = 1200; c->bit_ns = 2500; c->reset_us = 300;
	} else {
		return -1;
	}
	return 0;
}

static char *trim(char *s)
{
	char *e;
	while (*s && isspace((unsigned char)*s))
		s++;
	e = s + strlen(s);
	while (e > s && isspace((unsigned char)e[-1]))
		*--e = '\0';
	return s;
}

static int parse_int(const char *s, int lo, int hi, int *out)
{
	char *end;
	long v = strtol(s, &end, 10);
	if (end == s || *trim(end) != '\0' || v < lo || v > hi)
		return -1;
	*out = (int)v;
	return 0;
}

static int valid_order(const char *o)
{
	if (strlen(o) != 3)
		return 0;
	return strchr(o, 'R') && strchr(o, 'G') && strchr(o, 'B');
}

static int parse_output(config_t *c, char *val, const char **err)
{
	char *tok[3] = { NULL, NULL, NULL };
	int n = 0;
	output_cfg_t *o;
	const pin_info_t *pi;

	for (char *p = val; *p; p++)
		if (*p == ':' || *p == ',')
			*p = ' ';
	for (char *t = strtok(val, " \t"); t && n < 3; t = strtok(NULL, " \t"))
		tok[n++] = t;
	if (n < 2) {
		*err = "output needs: <pin> <pixels> [order]";
		return -1;
	}
	if (c->nout >= MAX_SLOTS) {
		*err = "too many outputs (max 8)";
		return -1;
	}
	pi = pin_lookup(tok[0]);
	if (!pi) {
		*err = "unknown pin (run pruddp --list-pins)";
		return -1;
	}
	for (int i = 0; i < c->nout; i++)
		if (strcmp(c->out[i].pin, pi->name) == 0) {
			*err = "pin used twice";
			return -1;
		}
	o = &c->out[c->nout];
	memset(o, 0, sizeof(*o));
	snprintf(o->pin, sizeof(o->pin), "%s", pi->name);
	o->r30_bit = pi->r30_bit;
	o->hdmi_audio = pi->hdmi_audio;
	if (parse_int(tok[1], 1, FRAME_MAX_WORDS, &o->pixels) < 0) {
		*err = "pixel count must be 1..3008";
		return -1;
	}
	snprintf(o->order, sizeof(o->order), "%s", "GRB");
	if (tok[2]) {
		char ord[4];
		if (strlen(tok[2]) != 3) {
			*err = "colour order must be 3 letters, e.g. GRB";
			return -1;
		}
		for (int i = 0; i < 3; i++)
			ord[i] = (char)toupper((unsigned char)tok[2][i]);
		ord[3] = '\0';
		if (!valid_order(ord)) {
			*err = "colour order must use R, G and B once each";
			return -1;
		}
		memcpy(o->order, ord, 4);
	}
	c->nout++;
	return 0;
}

int config_line(config_t *c, const char *line_in, const char **err)
{
	char buf[256], *line, *eq, *key, *val, *hash;

	snprintf(buf, sizeof(buf), "%s", line_in);
	hash = strchr(buf, '#');
	if (hash)
		*hash = '\0';
	line = trim(buf);
	if (*line == '\0')
		return 0;
	eq = strchr(line, '=');
	if (!eq) {
		*err = "expected key = value";
		return -1;
	}
	*eq = '\0';
	key = trim(line);
	val = trim(eq + 1);

	if (strcasecmp(key, "output") == 0)
		return parse_output(c, val, err);
	if (strcasecmp(key, "ddp_port") == 0) {
		if (parse_int(val, 1, 65535, &c->ddp_port) < 0) { *err = "bad port"; return -1; }
		return 0;
	}
	if (strcasecmp(key, "brightness") == 0) {
		if (parse_int(val, 0, 100, &c->brightness) < 0) { *err = "brightness is 0..100"; return -1; }
		return 0;
	}
	if (strcasecmp(key, "timing") == 0) {
		if (config_timing_preset(c, val) < 0) { *err = "timing is ws2812, sk6812 or ws2811-400k"; return -1; }
		return 0;
	}
	if (strcasecmp(key, "t0h_ns") == 0) {
		if (parse_int(val, 100, 2000, &c->t0h_ns) < 0) { *err = "t0h_ns is 100..2000"; return -1; }
		return 0;
	}
	if (strcasecmp(key, "t1h_ns") == 0) {
		if (parse_int(val, 200, 4000, &c->t1h_ns) < 0) { *err = "t1h_ns is 200..4000"; return -1; }
		return 0;
	}
	if (strcasecmp(key, "bit_ns") == 0) {
		if (parse_int(val, 600, 5000, &c->bit_ns) < 0) { *err = "bit_ns is 600..5000"; return -1; }
		return 0;
	}
	if (strcasecmp(key, "reset_us") == 0) {
		if (parse_int(val, 10, 2000, &c->reset_us) < 0) { *err = "reset_us is 10..2000"; return -1; }
		return 0;
	}
	if (strcasecmp(key, "idle_timeout") == 0) {
		if (parse_int(val, 0, 86400, &c->idle_timeout) < 0) { *err = "idle_timeout is 0..86400"; return -1; }
		return 0;
	}
	if (strcasecmp(key, "test") == 0) {
		if (strcasecmp(val, "off") == 0 || strcasecmp(val, "none") == 0)
			c->test[0] = '\0';
		else
			snprintf(c->test, sizeof(c->test), "%s", val);
		return 0;
	}
	*err = "unknown key";
	return -1;
}

int config_load(config_t *c, const char *path)
{
	FILE *f = fopen(path, "r");
	char line[256];
	int lineno = 0, bad = 0;

	if (!f) {
		perror(path);
		return -1;
	}
	while (fgets(line, sizeof(line), f)) {
		const char *err = NULL;
		lineno++;
		if (config_line(c, line, &err) < 0) {
			fprintf(stderr, "%s:%d: %s\n", path, lineno, err);
			bad = 1;
		}
	}
	fclose(f);
	return bad ? -1 : 0;
}

int config_finish(config_t *c, const char **err)
{
	int start = 0;

	if (c->nout == 0) {
		*err = "no output lines";
		return -1;
	}
	c->max_pixels = 0;
	for (int i = 0; i < c->nout; i++) {
		c->out[i].start = start;
		start += c->out[i].pixels;
		if (c->out[i].pixels > c->max_pixels)
			c->max_pixels = c->out[i].pixels;
	}
	c->total_pixels = start;
	if (c->max_pixels * c->nout > FRAME_MAX_WORDS) {
		*err = "longest strip x number of outputs must be <= 3008 (PRU shared RAM)";
		return -1;
	}
	if (!(c->t0h_ns < c->t1h_ns && c->t1h_ns < c->bit_ns)) {
		*err = "timing needs t0h_ns < t1h_ns < bit_ns";
		return -1;
	}
	/* the PRU loads the next pixel row after the last falling edge */
	if (c->bit_ns - c->t1h_ns < 400) {
		*err = "timing needs bit_ns - t1h_ns >= 400 ns";
		return -1;
	}
	return 0;
}
