/*
 * pruddp - layout of the PRU shared RAM block shared by the ARM daemon and
 * the PRU0 firmware. Plain #defines only, so both C and the PRU assembler
 * (through cpp) can include it.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 the pruddp authors
 */
#ifndef PRUDDP_SHARED_H
#define PRUDDP_SHARED_H

/* PRU shared RAM: 12 KB, at 0x00010000 for the PRU, 0x4A310000 for the ARM */
#define PRU_SHARED_RAM_PRU   0x00010000
#define PRU_SHARED_RAM_ARM   0x4A310000
#define PRU_SHARED_RAM_SIZE  0x3000

#define PRUDDP_MAGIC    0x50444450  /* "PDDP" */
#define PRUDDP_VERSION  1
#define STATUS_READY    0x59444552  /* "REDY": firmware booted, idle loop entered */

/* Control block: byte offsets from the start of shared RAM, 32-bit words */
#define CB_MAGIC      0x00  /* ARM writes PRUDDP_MAGIC once configured */
#define CB_VERSION    0x04  /* ARM writes PRUDDP_VERSION (informational) */
#define CB_CMD        0x08  /* ARM: CMD_SEND to send the frame; PRU: CMD_IDLE when done */
#define CB_NPIX       0x0C  /* pixels per slot (rows in the frame) */
#define CB_NSLOTS     0x10  /* words per row = number of outputs, 1..MAX_SLOTS */
#define CB_T0H        0x14  /* high time of a 0 bit, PRU cycles (5 ns) */
#define CB_T1H        0x18  /* high time of a 1 bit, PRU cycles */
#define CB_TBIT       0x1C  /* bit period, PRU cycles */
#define CB_TRESET     0x20  /* low time after the frame (latch), PRU cycles */
#define CB_ACTIVE     0x24  /* R30 mask of every output in use */
#define CB_SLOTBITS   0x28  /* 8 bytes: R30 bit number for slot 0..7 */
#define CB_FRAMES     0x30  /* PRU: frames sent since boot */
#define CB_STATUS     0x34  /* PRU: STATUS_READY after boot */
#define CB_HEARTBEAT  0x38  /* PRU: incremented about every microsecond while idle */
#define CB_FRAME      0x100 /* frame: NPIX rows x NSLOTS words, row-major */

#define CMD_IDLE   0
#define CMD_SEND   1
#define MAX_SLOTS  8

/* Each frame word holds one pixel for one output: 24 bits, sent MSB first,
 * already in the strip's wire order (e.g. G<<16 | R<<8 | B for GRB). */
#define FRAME_MAX_WORDS ((PRU_SHARED_RAM_SIZE - CB_FRAME) / 4)  /* 3008 */

#endif
