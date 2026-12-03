/*
 * pruddp - BeagleBone Black pins that PRU0 can drive from R30.
 * SPDX-License-Identifier: MIT
 */
#include "pins.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

static const pin_info_t pins[] = {
	{ "P9_31",  0, 1, NULL },
	{ "P9_29",  1, 1, NULL },
	{ "P9_30",  2, 0, NULL },
	{ "P9_28",  3, 1, NULL },
	{ "P9_92",  4, 0, "second ball of header pin P9_42; P9_42 itself must stay an input" },
	{ "P9_27",  5, 0, "no output on the tested stock Debian 12 image despite pruout mux; avoid - use P8_12" },
	{ "P9_91",  6, 0, "second ball of header pin P9_41; P9_41 itself must stay an input" },
	{ "P9_25",  7, 1, "on the BeagleBone Black this pin carries the 24.576 MHz audio clock; avoid" },
	{ "P8_12", 14, 0, NULL },
	{ "P8_11", 15, 0, NULL },
};

const pin_info_t *pin_table(int *count)
{
	*count = (int)(sizeof(pins) / sizeof(pins[0]));
	return pins;
}

const pin_info_t *pin_lookup(const char *name)
{
	char norm[8];
	size_t n = strlen(name);

	/* accept P9_30, p9_30, P9.30, P930 */
	if (n < 4 || n > 5 + 1)
		return NULL;
	if ((name[0] != 'P' && name[0] != 'p') || (name[1] != '8' && name[1] != '9'))
		return NULL;
	if (name[2] == '_' || name[2] == '.')
		snprintf(norm, sizeof(norm), "P%c_%s", name[1], name + 3);
	else
		snprintf(norm, sizeof(norm), "P%c_%s", name[1], name + 2);

	for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); i++)
		if (strcasecmp(norm, pins[i].name) == 0)
			return &pins[i];
	return NULL;
}

int pin_set_pruout(const char *name, const char *sysfs_root)
{
	char path[256];
	int fd;
	ssize_t w;

	snprintf(path, sizeof(path), "%s/ocp:%s_pinmux/state", sysfs_root, name);
	fd = open(path, O_WRONLY);
	if (fd < 0) {
		fprintf(stderr, "pruddp: cannot open %s: %s\n", path, strerror(errno));
		fprintf(stderr, "pruddp: is enable_uboot_cape_universal=1 set in /boot/uEnv.txt?\n");
		return -1;
	}
	w = write(fd, "pruout", 6);
	if (w != 6) {
		fprintf(stderr, "pruddp: cannot set %s to pruout: %s\n", name, strerror(errno));
		close(fd);
		return -1;
	}
	close(fd);
	return 0;
}
