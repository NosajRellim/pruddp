/* SPDX-License-Identifier: MIT */
#ifndef PRUDDP_PRU_H
#define PRUDDP_PRU_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"

#define PRUDDP_FIRMWARE   "pruddp-pru0.elf"   /* in /lib/firmware */
#define PRU0_RPROC_NAME   "4a334000.pru"      /* AM335x PRU-ICSS PRU0 */

typedef struct {
	volatile uint32_t *shm;   /* PRU shared RAM, 12 KB */
	int  fd;
	int  fake;                /* 1 = memory-mapped file instead of hardware */
	char rproc[128];          /* /sys/class/remoteproc/remoteprocN */
} pru_t;

/* Start the firmware on PRU0 and map shared RAM. With fake_file set, map
 * that file instead and touch no hardware (used by the tests). */
int      pru_open(pru_t *p, const char *fake_file, const char *rproc_root);
/* Write the control block for this configuration. */
int      pru_setup(pru_t *p, const config_t *c);
/* Wait until the PRU has finished the previous frame. 0 = idle, -1 = timeout. */
int      pru_wait_idle(pru_t *p, int timeout_ms);
/* Copy a frame into shared RAM and tell the PRU to send it. */
int      pru_send(pru_t *p, const uint32_t *words, size_t nwords);
uint32_t pru_frames_sent(pru_t *p);
/* Blank the strips (if configured), stop PRU0 when 'stop' is set, unmap. */
void     pru_close(pru_t *p, const config_t *c, int stop);

#endif
