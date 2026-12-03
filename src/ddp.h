/* SPDX-License-Identifier: MIT */
#ifndef PRUDDP_DDP_H
#define PRUDDP_DDP_H

#include <stddef.h>
#include <stdint.h>

#define DDP_PORT        4048
#define DDP_HDR_LEN     10
#define DDP_FLAG_VER1   0x40
#define DDP_FLAG_VER_MASK 0xC0
#define DDP_FLAG_TIME   0x10
#define DDP_FLAG_STORE  0x08
#define DDP_FLAG_REPLY  0x04
#define DDP_FLAG_QUERY  0x02
#define DDP_FLAG_PUSH   0x01
#define DDP_ID_DEFAULT  1
#define DDP_ID_ALL      255
#define DDP_TYPE_RGBW8  0x1B

typedef struct {
	uint8_t *rgb;       /* frame buffer, 3 bytes per pixel, R G B */
	size_t   len;       /* bytes in rgb */
	int      seen_push; /* the sender uses PUSH flags */
	unsigned packets, pushes, ignored, bad;
} ddp_state_t;

typedef enum {
	DDP_BAD = -1,      /* malformed packet */
	DDP_IGNORED = 0,   /* valid, but not pixel data for us */
	DDP_DATA = 1,      /* pixel data stored, frame not complete */
	DDP_SHOW = 2,      /* pixel data stored, show the frame now */
} ddp_result_t;

/* Store the pixel data of one UDP payload in s->rgb.
 * A frame is shown on a PUSH flag; senders that never set PUSH get
 * the frame shown when a packet reaches the end of the buffer. */
ddp_result_t ddp_handle(ddp_state_t *s, const uint8_t *pkt, size_t n);

#endif
