/* SPDX-License-Identifier: MIT */
#ifndef PRUDDP_PINS_H
#define PRUDDP_PINS_H

/* A BeagleBone Black header pin that PRU0 can drive directly from R30. */
typedef struct {
	const char *name;      /* header pin, e.g. "P9_30" */
	int         r30_bit;   /* PRU0 R30 bit that drives it */
	int         hdmi_audio;/* 1 = used by HDMI audio unless that overlay is off */
	const char *note;      /* caveat shown by --list-pins, or NULL */
} pin_info_t;

const pin_info_t *pin_lookup(const char *name);
const pin_info_t *pin_table(int *count);

/* Switch a pin to PRU output through the cape-universal pinmux helper.
 * Returns 0 on success, -1 with a message on stderr. */
int pin_set_pruout(const char *name, const char *sysfs_root);

#endif
