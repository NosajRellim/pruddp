/*
 * pruddp - PRU0 firmware: sends WS281x-style pixel data on up to 8 PRU0
 * R30 output pins at the same time.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 the pruddp authors
 *
 * The ARM daemon writes a control block and a frame into PRU shared RAM
 * (layout in shared.h) and sets CB_CMD = CMD_SEND. This code clocks the
 * frame out on every active output in parallel, holds the lines low for the
 * latch time, counts the frame and clears CB_CMD.
 *
 * Every edge is scheduled from the PRU cycle counter (5 ns per cycle at
 * 200 MHz). The work between two edges only has to fit inside its window;
 * it does not set the timing.
 *
 * Register use
 *   r0.b0   bytes per frame row (nslots * 4)   r1   scratch, cycle count
 *   r2      pixels left                        r3   nslots
 *   r4      T0H    r5 T1H    r6 TBIT    r7 TRESET   (cycles)
 *   r8      frame read pointer                 r9   outputs whose bit is 1
 *   r10-r17 colour word of slot 0..7           r18  bit index, 23..0
 *   r19     start time of the current bit      r20  shared RAM base
 *   r21     R30 bit number of slot 0..3        r22  slot 4..7 (one byte each)
 *   r23     PRU0 control register base         r24  edge time
 *   r25     magic value                        r26  heartbeat counter
 *   r29     R30 mask of all active outputs     r30  output pins
 */
#include "shared.h"

#define PRU0_CTRL     0x00022000
#define CTRL_CTR_EN   3      /* CTRL bit 3: cycle counter enable */
#define CTRL_CYCLE    0x0C   /* CYCLE register offset in the control block */
#define FIRST_EDGE    200    /* cycles from counter restart to the first bit */
#define IDLE_SPIN     100    /* idle poll delay, 2 cycles per count (~1 us) */

	.section .text.start, "ax"
	.global	_start
_start:
	ldi	r30, 0
	ldi32	r20, PRU_SHARED_RAM_PRU
	ldi32	r23, PRU0_CTRL

	/* Enable the cycle counter, keeping the other CTRL bits. */
	lbbo	&r1, r23, 0, 4
	set	r1, r1, CTRL_CTR_EN
	sbbo	&r1, r23, 0, 4

	/* Drop any request left in shared RAM, then report that we are up. */
	ldi	r1, 0
	sbbo	&r1, r20, CB_MAGIC, 4
	sbbo	&r1, r20, CB_CMD, 4
	ldi32	r1, STATUS_READY
	sbbo	&r1, r20, CB_STATUS, 4
	ldi32	r25, PRUDDP_MAGIC
	ldi	r26, 0

idle:
	ldi	r30, 0
	add	r26, r26, 1
	sbbo	&r26, r20, CB_HEARTBEAT, 4
	ldi	r1, IDLE_SPIN
idle_spin:
	sub	r1, r1, 1
	qbne	idle_spin, r1, 0
	lbbo	&r1, r20, CB_MAGIC, 4
	qbne	idle, r1, r25
	lbbo	&r1, r20, CB_CMD, 4
	qbne	idle, r1, CMD_SEND

	/* r2..r7 = NPIX, NSLOTS, T0H, T1H, TBIT, TRESET */
	lbbo	&r2, r20, CB_NPIX, 24
	lbbo	&r29, r20, CB_ACTIVE, 4
	lbbo	&r21, r20, CB_SLOTBITS, 8
	qbeq	frame_end, r2, 0
	qbeq	frame_end, r3, 0
	qblt	frame_end, r3, MAX_SLOTS     /* jumps when MAX_SLOTS < nslots */

	lsl	r0, r3, 2                    /* r0.b0 = bytes per row */
	zero	r10, 32                      /* slots without data send 0 */

	/* Restart the cycle counter so it cannot saturate during the frame. */
	lbbo	&r1, r23, 0, 4
	clr	r1, r1, CTRL_CTR_EN
	sbbo	&r1, r23, 0, 4
	ldi	r24, 0
	sbbo	&r24, r23, CTRL_CYCLE, 4
	set	r1, r1, CTRL_CTR_EN
	sbbo	&r1, r23, 0, 4

	/* First pixel row. */
	ldi	r8, CB_FRAME
	add	r8, r8, r20
	lbbo	&r10, r8, 0, r0.b0
	add	r8, r8, r0.b0
	ldi	r18, 23
	ldi	r19, FIRST_EDGE

bit_loop:
	/* r9 = active outputs whose current bit is 1 */
	ldi	r9, 0
	qbbc	slot0_done, r10, r18
	set	r9, r9, r21.b0
slot0_done:
	qbbc	slot1_done, r11, r18
	set	r9, r9, r21.b1
slot1_done:
	qbbc	slot2_done, r12, r18
	set	r9, r9, r21.b2
slot2_done:
	qbbc	slot3_done, r13, r18
	set	r9, r9, r21.b3
slot3_done:
	qbbc	slot4_done, r14, r18
	set	r9, r9, r22.b0
slot4_done:
	qbbc	slot5_done, r15, r18
	set	r9, r9, r22.b1
slot5_done:
	qbbc	slot6_done, r16, r18
	set	r9, r9, r22.b2
slot6_done:
	qbbc	slot7_done, r17, r18
	set	r9, r9, r22.b3
slot7_done:
	and	r9, r9, r29

wait_start:
	lbbo	&r1, r23, CTRL_CYCLE, 4
	qblt	wait_start, r19, r1          /* loop while cycle < start */
	mov	r30, r29                     /* every active output goes high */
	add	r24, r19, r4
wait_t0h:
	lbbo	&r1, r23, CTRL_CYCLE, 4
	qblt	wait_t0h, r24, r1
	mov	r30, r9                      /* outputs sending 0 go low */
	add	r24, r19, r5
wait_t1h:
	lbbo	&r1, r23, CTRL_CYCLE, 4
	qblt	wait_t1h, r24, r1
	ldi	r30, 0                       /* outputs sending 1 go low */
	add	r19, r19, r6                 /* start of the next bit */
	qbeq	next_pixel, r18, 0
	sub	r18, r18, 1
	qba	bit_loop

next_pixel:
	sub	r2, r2, 1
	qbeq	frame_done, r2, 0
	lbbo	&r10, r8, 0, r0.b0
	add	r8, r8, r0.b0
	ldi	r18, 23
	qba	bit_loop

frame_done:
	/* Hold every line low for the latch time, then count the frame. */
	add	r24, r19, r7
wait_reset:
	lbbo	&r1, r23, CTRL_CYCLE, 4
	qblt	wait_reset, r24, r1
	lbbo	&r1, r20, CB_FRAMES, 4
	add	r1, r1, 1
	sbbo	&r1, r20, CB_FRAMES, 4

frame_end:
	ldi	r1, CMD_IDLE
	sbbo	&r1, r20, CB_CMD, 4
	qba	idle

/*
 * Empty remoteproc resource table (version 1, no entries). The firmware
 * needs nothing from the kernel; the table only keeps loaders that expect
 * one happy. It sits at the start of PRU0 data RAM, which nothing else uses.
 */
	.section .resource_table, "aw"
	.p2align 2
	.global	pru_remoteproc_ResourceTable
pru_remoteproc_ResourceTable:
	.long	1, 0, 0, 0
