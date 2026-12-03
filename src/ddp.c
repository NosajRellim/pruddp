/*
 * pruddp - Distributed Display Protocol (DDP) receiver, pixel data only.
 * Protocol: http://www.3waylabs.com/ddp/  (10-byte header, optional
 * 4-byte timecode, big-endian offset and length, PUSH flag ends a frame).
 * SPDX-License-Identifier: MIT
 */
#include "ddp.h"

#include <string.h>

ddp_result_t ddp_handle(ddp_state_t *s, const uint8_t *pkt, size_t n)
{
	uint8_t flags, type, id;
	size_t hdr, avail;
	uint32_t offset, len;

	if (n < DDP_HDR_LEN) {
		s->bad++;
		return DDP_BAD;
	}
	flags = pkt[0];
	type = pkt[2];
	id = pkt[3];
	if ((flags & DDP_FLAG_VER_MASK) != DDP_FLAG_VER1) {
		s->bad++;
		return DDP_BAD;
	}
	hdr = DDP_HDR_LEN + ((flags & DDP_FLAG_TIME) ? 4 : 0);
	if (n < hdr) {
		s->bad++;
		return DDP_BAD;
	}
	s->packets++;

	/* queries, replies and the JSON/DMX ids are not pixel data */
	if (flags & (DDP_FLAG_QUERY | DDP_FLAG_REPLY)) {
		s->ignored++;
		return DDP_IGNORED;
	}
	if (!(id == DDP_ID_DEFAULT || id == DDP_ID_ALL || id == 0)) {
		s->ignored++;
		return DDP_IGNORED;
	}
	if (type == DDP_TYPE_RGBW8) {   /* RGBW is not supported yet */
		s->ignored++;
		return DDP_IGNORED;
	}

	offset = ((uint32_t)pkt[4] << 24) | ((uint32_t)pkt[5] << 16) |
		 ((uint32_t)pkt[6] << 8) | pkt[7];
	len = ((uint32_t)pkt[8] << 8) | pkt[9];
	avail = n - hdr;
	if (len > avail)
		len = (uint32_t)avail;

	if (offset < s->len && len > 0) {
		size_t copy = len;
		if (offset + copy > s->len)
			copy = s->len - offset;
		memcpy(s->rgb + offset, pkt + hdr, copy);
	}

	if (flags & DDP_FLAG_PUSH) {
		s->seen_push = 1;
		s->pushes++;
		return DDP_SHOW;
	}
	if (!s->seen_push && (size_t)offset + len >= s->len)
		return DDP_SHOW;
	return DDP_DATA;
}
