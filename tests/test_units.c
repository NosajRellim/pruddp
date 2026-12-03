/*
 * pruddp - unit tests (run on any Linux host, no hardware).
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "ddp.h"
#include "frame.h"
#include "patterns.h"
#include "pins.h"

static int failures, checks;

#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
	fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static config_t make_cfg(const char *const *lines)
{
	config_t c;
	const char *err = NULL;
	config_defaults(&c);
	for (int i = 0; lines[i]; i++)
		if (config_line(&c, lines[i], &err) < 0) {
			fprintf(stderr, "config line '%s': %s\n", lines[i], err);
			exit(1);
		}
	if (config_finish(&c, &err) < 0) {
		fprintf(stderr, "config_finish: %s\n", err);
		exit(1);
	}
	return c;
}

static size_t ddp_pkt(uint8_t *b, uint8_t flags, uint8_t id, uint32_t off,
		      const uint8_t *data, uint16_t len)
{
	b[0] = flags; b[1] = 0; b[2] = 0x0B; b[3] = id;
	b[4] = (uint8_t)(off >> 24); b[5] = (uint8_t)(off >> 16);
	b[6] = (uint8_t)(off >> 8); b[7] = (uint8_t)off;
	b[8] = (uint8_t)(len >> 8); b[9] = (uint8_t)len;
	memcpy(b + 10, data, len);
	return 10u + len;
}

static void test_pins(void)
{
	CHECK(pin_lookup("P9_30") && pin_lookup("P9_30")->r30_bit == 2);
	CHECK(pin_lookup("p9.27") && pin_lookup("p9.27")->r30_bit == 5);
	CHECK(pin_lookup("P812") && pin_lookup("P812")->r30_bit == 14);
	CHECK(pin_lookup("P8_11") && pin_lookup("P8_11")->r30_bit == 15);
	CHECK(pin_lookup("P9_31") && pin_lookup("P9_31")->hdmi_audio == 1);
	CHECK(pin_lookup("P9_30")->hdmi_audio == 0);
	CHECK(pin_lookup("P9_12") == NULL);
	CHECK(pin_lookup("P8_1") == NULL);
	CHECK(pin_lookup("X9_30") == NULL);
}

static void test_config(void)
{
	const char *const l1[] = { "output = P9_30 300 GRB", "output = P9_27:150:rgb  # comment",
				   "output = P8_12 300", "brightness = 50", "idle_timeout=0", NULL };
	config_t c = make_cfg(l1);
	const char *err = NULL;
	config_t d;

	CHECK(c.nout == 3);
	CHECK(c.total_pixels == 750);
	CHECK(c.max_pixels == 300);
	CHECK(c.out[0].start == 0 && c.out[1].start == 300 && c.out[2].start == 450);
	CHECK(strcmp(c.out[1].order, "RGB") == 0);
	CHECK(strcmp(c.out[2].order, "GRB") == 0);
	CHECK(c.brightness == 50 && c.idle_timeout == 0);
	CHECK(c.t0h_ns == 350 && c.t1h_ns == 700 && c.bit_ns == 1250 && c.reset_us == 300);

	config_defaults(&d);
	CHECK(config_line(&d, "output = P9_12 10", &err) < 0);            /* not a PRU pin */
	CHECK(config_line(&d, "output = P9_30 0", &err) < 0);             /* zero pixels */
	CHECK(config_line(&d, "output = P9_30 10 GGB", &err) < 0);        /* bad order */
	CHECK(config_line(&d, "output = P9_30 10", &err) == 0);
	CHECK(config_line(&d, "output = P9_30 10", &err) < 0);            /* duplicate */
	CHECK(config_line(&d, "colour = red", &err) < 0);                 /* unknown key */
	CHECK(config_line(&d, "brightness = 101", &err) < 0);
	CHECK(config_line(&d, "timing = sk6812", &err) == 0 && d.t0h_ns == 300);
	CHECK(config_line(&d, "   # only a comment", &err) == 0);

	config_defaults(&d);
	CHECK(config_finish(&d, &err) < 0);                                /* no outputs */
	config_defaults(&d);
	config_line(&d, "output = P9_30 1504", &err);
	config_line(&d, "output = P9_27 1504", &err);
	CHECK(config_finish(&d, &err) == 0);                               /* 3008 words fits */
	config_line(&d, "output = P8_12 10", &err);
	CHECK(config_finish(&d, &err) < 0);                                /* 3 x 1504 does not */
	config_defaults(&d);
	config_line(&d, "output = P9_30 10", &err);
	config_line(&d, "t1h_ns = 1000", &err);
	CHECK(config_finish(&d, &err) < 0);                                /* < 400 ns after T1H */
}

static void test_frame(void)
{
	const char *const l1[] = { "output = P9_30 3 GRB", "output = P9_27 2 RGB", NULL };
	config_t c = make_cfg(l1);
	uint8_t rgb[5 * 3];
	uint32_t w[16];
	size_t n;

	CHECK(frame_pack("GRB", 0x11, 0x22, 0x33, 100) == 0x221133);
	CHECK(frame_pack("RGB", 0x11, 0x22, 0x33, 100) == 0x112233);
	CHECK(frame_pack("BRG", 0x11, 0x22, 0x33, 100) == 0x331122);
	CHECK(frame_pack("RGB", 200, 100, 0, 50) == ((100u << 16) | (50u << 8)));
	CHECK(frame_pack("RGB", 255, 255, 255, 0) == 0);

	for (int i = 0; i < 15; i++)
		rgb[i] = (uint8_t)(i + 1);
	n = frame_build(&c, rgb, w);
	CHECK(n == 6);  /* 3 rows x 2 outputs */
	/* row 0: output0 pixel0 = rgb[0..2] in GRB, output1 pixel0 = rgb[9..11] in RGB */
	CHECK(w[0] == frame_pack("GRB", 1, 2, 3, 100));
	CHECK(w[1] == frame_pack("RGB", 10, 11, 12, 100));
	CHECK(w[2] == frame_pack("GRB", 4, 5, 6, 100));
	CHECK(w[3] == frame_pack("RGB", 13, 14, 15, 100));
	CHECK(w[4] == frame_pack("GRB", 7, 8, 9, 100));
	CHECK(w[5] == 0);  /* output1 has only 2 pixels */
}

static void test_ddp(void)
{
	uint8_t buf[30] = { 0 }, pkt[64], data[12];
	ddp_state_t s;
	size_t n;

	memset(&s, 0, sizeof(s));
	s.rgb = buf;
	s.len = sizeof(buf);
	for (int i = 0; i < 12; i++)
		data[i] = (uint8_t)(0xA0 + i);

	n = ddp_pkt(pkt, DDP_FLAG_VER1, 1, 0, data, 12);
	CHECK(ddp_handle(&s, pkt, n) == DDP_DATA);
	CHECK(memcmp(buf, data, 12) == 0);

	n = ddp_pkt(pkt, DDP_FLAG_VER1 | DDP_FLAG_PUSH, 1, 12, data, 6);
	CHECK(ddp_handle(&s, pkt, n) == DDP_SHOW);
	CHECK(memcmp(buf + 12, data, 6) == 0);
	CHECK(s.seen_push == 1);

	/* data past the end of the buffer is clipped */
	n = ddp_pkt(pkt, DDP_FLAG_VER1, 1, 24, data, 12);
	CHECK(ddp_handle(&s, pkt, n) == DDP_DATA);   /* push seen before: no end-of-buffer show */
	CHECK(memcmp(buf + 24, data, 6) == 0);

	/* offset beyond the buffer stores nothing */
	n = ddp_pkt(pkt, DDP_FLAG_VER1 | DDP_FLAG_PUSH, 1, 100, data, 12);
	CHECK(ddp_handle(&s, pkt, n) == DDP_SHOW);

	/* timecode flag moves the data by 4 bytes */
	memset(buf, 0, sizeof(buf));
	n = ddp_pkt(pkt, DDP_FLAG_VER1 | DDP_FLAG_TIME | DDP_FLAG_PUSH, 1, 0, data, 12);
	CHECK(ddp_handle(&s, pkt, n) == DDP_SHOW);
	CHECK(memcmp(buf, data + 4, 8) == 0);   /* first 4 data bytes were the timecode */

	/* ignored: query, reply, other ids, RGBW */
	n = ddp_pkt(pkt, DDP_FLAG_VER1 | DDP_FLAG_QUERY, 1, 0, data, 3);
	CHECK(ddp_handle(&s, pkt, n) == DDP_IGNORED);
	n = ddp_pkt(pkt, DDP_FLAG_VER1 | DDP_FLAG_REPLY, 1, 0, data, 3);
	CHECK(ddp_handle(&s, pkt, n) == DDP_IGNORED);
	n = ddp_pkt(pkt, DDP_FLAG_VER1 | DDP_FLAG_PUSH, 250, 0, data, 3);
	CHECK(ddp_handle(&s, pkt, n) == DDP_IGNORED);
	n = ddp_pkt(pkt, DDP_FLAG_VER1 | DDP_FLAG_PUSH, 1, 0, data, 4);
	pkt[2] = DDP_TYPE_RGBW8;
	CHECK(ddp_handle(&s, pkt, n) == DDP_IGNORED);

	/* malformed: short, wrong version, length larger than the payload */
	CHECK(ddp_handle(&s, pkt, 5) == DDP_BAD);
	n = ddp_pkt(pkt, 0x80, 1, 0, data, 3);
	CHECK(ddp_handle(&s, pkt, n) == DDP_BAD);
	memset(buf, 0, sizeof(buf));
	n = ddp_pkt(pkt, DDP_FLAG_VER1 | DDP_FLAG_PUSH, 1, 0, data, 6);
	pkt[9] = 200;                                   /* claims 200 bytes, has 6 */
	CHECK(ddp_handle(&s, pkt, n) == DDP_SHOW);
	CHECK(memcmp(buf, data, 6) == 0 && buf[6] == 0);

	/* a sender without PUSH: show when the data reaches the end */
	memset(&s, 0, sizeof(s));
	s.rgb = buf;
	s.len = 18;
	n = ddp_pkt(pkt, DDP_FLAG_VER1, 1, 0, data, 12);
	CHECK(ddp_handle(&s, pkt, n) == DDP_DATA);
	n = ddp_pkt(pkt, DDP_FLAG_VER1, 1, 12, data, 6);
	CHECK(ddp_handle(&s, pkt, n) == DDP_SHOW);
}

static void test_patterns(void)
{
	const char *const l1[] = { "output = P9_30 10", "output = P9_27 4", NULL };
	config_t c = make_cfg(l1);
	uint8_t rgb[14 * 3];

	CHECK(pattern_valid("rainbow") && pattern_valid("CHASE") && !pattern_valid("disco"));
	pattern_render("red", &c, rgb, 0);
	CHECK(rgb[0] == 255 && rgb[1] == 0 && rgb[2] == 0 && rgb[13 * 3] == 255);
	pattern_render("chase", &c, rgb, 5);
	CHECK(rgb[5 * 3] == 255 && rgb[4 * 3] == 0);         /* output0 pixel 5 lit */
	CHECK(rgb[(10 + 1) * 3] == 255);                       /* output1: 5 % 4 = 1 */
	pattern_render("off", &c, rgb, 3);
	CHECK(rgb[0] == 0 && rgb[41] == 0);
}

int main(void)
{
	test_pins();
	test_config();
	test_frame();
	test_ddp();
	test_patterns();
	printf("%d checks, %d failures\n", checks, failures);
	return failures ? 1 : 0;
}
