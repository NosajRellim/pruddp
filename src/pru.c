/*
 * pruddp - PRU0 control: remoteproc firmware loading and shared RAM access.
 * SPDX-License-Identifier: MIT
 *
 * The stock BeagleBoard.org kernel runs the PRUs under remoteproc
 * (pru_rproc). We load our firmware through sysfs and talk to it through
 * PRU shared RAM mapped from /dev/mem (needs root).
 */
#include "pru.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define W(off) (p->shm[(off) / 4])

static void sleep_us(long us)
{
	struct timespec ts = { us / 1000000, (us % 1000000) * 1000 };
	nanosleep(&ts, NULL);
}

static int read_str(const char *path, char *buf, size_t n)
{
	int fd = open(path, O_RDONLY);
	ssize_t r;

	if (fd < 0)
		return -1;
	r = read(fd, buf, n - 1);
	close(fd);
	if (r < 0)
		return -1;
	buf[r] = '\0';
	while (r > 0 && (buf[r - 1] == '\n' || buf[r - 1] == ' '))
		buf[--r] = '\0';
	return 0;
}

static int write_str(const char *path, const char *s)
{
	int fd = open(path, O_WRONLY);
	ssize_t len = (ssize_t)strlen(s), w;

	if (fd < 0)
		return -1;
	w = write(fd, s, (size_t)len);
	close(fd);
	return w == len ? 0 : -1;
}

static int rproc_attr(const pru_t *p, const char *attr, char *path, size_t n)
{
	int r = snprintf(path, n, "%s/%s", p->rproc, attr);
	return (r < 0 || (size_t)r >= n) ? -1 : 0;
}

static int find_rproc(const char *root, char *out, size_t n)
{
	DIR *d = opendir(root);
	struct dirent *e;
	char path[512], name[64];
	int r;

	if (!d)
		return -1;
	while ((e = readdir(d))) {
		if (strncmp(e->d_name, "remoteproc", 10) != 0)
			continue;
		r = snprintf(path, sizeof(path), "%s/%s/name", root, e->d_name);
		if (r < 0 || (size_t)r >= sizeof(path))
			continue;
		if (read_str(path, name, sizeof(name)) == 0 && strcmp(name, PRU0_RPROC_NAME) == 0) {
			r = snprintf(out, n, "%s/%s", root, e->d_name);
			closedir(d);
			return (r < 0 || (size_t)r >= n) ? -1 : 0;
		}
	}
	closedir(d);
	return -1;
}

static uint32_t ns_to_cycles(int ns)
{
	return (uint32_t)((ns + 2) / 5);   /* PRU clock 200 MHz */
}

static int start_firmware(pru_t *p)
{
	char path[192], state[32];

	if (rproc_attr(p, "state", path, sizeof(path)) < 0 || read_str(path, state, sizeof(state)) < 0) {
		fprintf(stderr, "pruddp: cannot read %s/state: %s\n", p->rproc, strerror(errno));
		return -1;
	}
	if (strcmp(state, "running") == 0) {
		if (write_str(path, "stop") < 0) {
			fprintf(stderr, "pruddp: cannot stop PRU0: %s\n", strerror(errno));
			return -1;
		}
	}
	if (rproc_attr(p, "firmware", path, sizeof(path)) < 0 || write_str(path, PRUDDP_FIRMWARE) < 0) {
		fprintf(stderr, "pruddp: cannot set PRU0 firmware: %s\n", strerror(errno));
		return -1;
	}
	if (rproc_attr(p, "state", path, sizeof(path)) < 0 || write_str(path, "start") < 0) {
		fprintf(stderr, "pruddp: cannot start PRU0 with /lib/firmware/%s: %s (see dmesg)\n",
			PRUDDP_FIRMWARE, strerror(errno));
		return -1;
	}
	if (read_str(path, state, sizeof(state)) < 0 || strcmp(state, "running") != 0) {
		fprintf(stderr, "pruddp: PRU0 state is '%s' after start (see dmesg)\n", state);
		return -1;
	}
	return 0;
}

int pru_open(pru_t *p, const char *fake_file, const char *rproc_root)
{
	memset(p, 0, sizeof(*p));
	p->fd = -1;

	if (fake_file) {
		p->fake = 1;
		p->fd = open(fake_file, O_RDWR | O_CREAT | O_TRUNC, 0644);
		if (p->fd < 0 || ftruncate(p->fd, PRU_SHARED_RAM_SIZE) < 0) {
			perror(fake_file);
			return -1;
		}
		p->shm = mmap(NULL, PRU_SHARED_RAM_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, p->fd, 0);
		if (p->shm == MAP_FAILED) {
			p->shm = NULL;
			perror("mmap");
			return -1;
		}
		return 0;
	}

	if (find_rproc(rproc_root, p->rproc, sizeof(p->rproc)) < 0) {
		fprintf(stderr, "pruddp: PRU0 (%s) not found under %s; is pru_rproc loaded?\n",
			PRU0_RPROC_NAME, rproc_root);
		return -1;
	}
	if (start_firmware(p) < 0)
		return -1;

	p->fd = open("/dev/mem", O_RDWR | O_SYNC);
	if (p->fd < 0) {
		perror("/dev/mem (run as root)");
		return -1;
	}
	p->shm = mmap(NULL, PRU_SHARED_RAM_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED,
		      p->fd, PRU_SHARED_RAM_ARM);
	if (p->shm == MAP_FAILED) {
		p->shm = NULL;
		perror("mmap PRU shared RAM");
		return -1;
	}

	/* The firmware reports READY and then counts a heartbeat while idle. */
	for (int i = 0; i < 1000; i++) {
		if (W(CB_STATUS) == STATUS_READY) {
			uint32_t hb = W(CB_HEARTBEAT);
			sleep_us(5000);
			if (W(CB_HEARTBEAT) != hb)
				return 0;
		}
		sleep_us(1000);
	}
	fprintf(stderr, "pruddp: PRU0 firmware did not report ready\n");
	return -1;
}

int pru_setup(pru_t *p, const config_t *c)
{
	uint32_t active = 0, slotbits[2] = { 0, 0 };

	if (c->nout < 1 || c->nout > MAX_SLOTS ||
	    (size_t)c->max_pixels * (size_t)c->nout > FRAME_MAX_WORDS)
		return -1;
	for (int s = 0; s < c->nout; s++) {
		uint32_t bit = (uint32_t)c->out[s].r30_bit;
		active |= 1u << bit;
		slotbits[s / 4] |= bit << (8 * (s % 4));
	}

	W(CB_MAGIC) = 0;              /* firmware ignores us while we update */
	W(CB_CMD) = CMD_IDLE;
	W(CB_VERSION) = PRUDDP_VERSION;
	W(CB_NPIX) = (uint32_t)c->max_pixels;
	W(CB_NSLOTS) = (uint32_t)c->nout;
	W(CB_T0H) = ns_to_cycles(c->t0h_ns);
	W(CB_T1H) = ns_to_cycles(c->t1h_ns);
	W(CB_TBIT) = ns_to_cycles(c->bit_ns);
	W(CB_TRESET) = (uint32_t)c->reset_us * 200u;
	W(CB_ACTIVE) = active;
	W(CB_SLOTBITS) = slotbits[0];
	W(CB_SLOTBITS + 4) = slotbits[1];
	for (size_t i = 0; i < FRAME_MAX_WORDS; i++)
		p->shm[CB_FRAME / 4 + i] = 0;
	__sync_synchronize();
	W(CB_MAGIC) = PRUDDP_MAGIC;
	__sync_synchronize();
	return 0;
}

int pru_wait_idle(pru_t *p, int timeout_ms)
{
	if (p->fake)
		return 0;
	for (long waited = 0; waited <= (long)timeout_ms * 1000; waited += 100) {
		if (W(CB_CMD) == CMD_IDLE)
			return 0;
		sleep_us(100);
	}
	return -1;
}

int pru_send(pru_t *p, const uint32_t *words, size_t nwords)
{
	volatile uint32_t *f = p->shm + CB_FRAME / 4;

	if (nwords > FRAME_MAX_WORDS)
		return -1;
	for (size_t i = 0; i < nwords; i++)
		f[i] = words[i];
	__sync_synchronize();
	W(CB_CMD) = CMD_SEND;
	__sync_synchronize();
	return 0;
}

uint32_t pru_frames_sent(pru_t *p)
{
	return p->shm ? W(CB_FRAMES) : 0;
}

void pru_close(pru_t *p, const config_t *c, int stop)
{
	char path[192];

	if (p->shm) {
		if (c && !p->fake && W(CB_MAGIC) == PRUDDP_MAGIC) {
			static uint32_t zeros[FRAME_MAX_WORDS];
			size_t n = (size_t)c->max_pixels * (size_t)c->nout;
			if (pru_wait_idle(p, 200) == 0) {
				pru_send(p, zeros, n);
				pru_wait_idle(p, 500);
			}
		}
		if (!p->fake)
			W(CB_MAGIC) = 0;
		munmap((void *)p->shm, PRU_SHARED_RAM_SIZE);
		p->shm = NULL;
	}
	if (p->fd >= 0)
		close(p->fd);
	p->fd = -1;
	if (stop && !p->fake && p->rproc[0] && rproc_attr(p, "state", path, sizeof(path)) == 0)
		write_str(path, "stop");
}
