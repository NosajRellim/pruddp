/*
 * pruddp - drive WS281x / NeoPixel strips from a BeagleBone Black's PRU0,
 * fed by DDP over the network (LedFx, xLights, WLED-style senders).
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 the pruddp authors
 */
#include <arpa/inet.h>
#include <errno.h>
#include <getopt.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "config.h"
#include "ddp.h"
#include "frame.h"
#include "patterns.h"
#include "pins.h"
#include "pru.h"

#define PRUDDP_VERSION_STR "0.1.0"
#define DEFAULT_CONFIG     "/etc/pruddp.conf"

static volatile sig_atomic_t stop_requested;
static int verbose;

static void on_signal(int sig)
{
	(void)sig;
	stop_requested = 1;
}

static void logmsg(int level, const char *fmt, ...)
{
	va_list ap;
	if (level > verbose)
		return;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
}

static double now_s(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void usage(void)
{
	printf("usage: pruddp [options]\n"
	       "  -c, --config FILE    configuration (default %s)\n"
	       "  -t, --test PATTERN   show a test pattern instead of DDP:\n"
	       "                       rainbow chase white red green blue off\n"
	       "      --list-pins      print the pins PRU0 can drive and exit\n"
	       "      --check          check the configuration and exit\n"
	       "      --fake FILE      no hardware: write frames to FILE (tests)\n"
	       "      --exit-after N   exit after sending N frames (tests)\n"
	       "  -v, --verbose        more logging (repeat for more)\n"
	       "  -V, --version\n", DEFAULT_CONFIG);
}

static void list_pins(void)
{
	int n;
	const pin_info_t *t = pin_table(&n);

	printf("pin    R30 bit  needs HDMI audio off  note\n");
	for (int i = 0; i < n; i++)
		printf("%-6s %4d     %-20s  %s\n", t[i].name, t[i].r30_bit,
		       t[i].hdmi_audio ? "yes" : "no", t[i].note ? t[i].note : "");
}

static int open_socket(int port)
{
	int fd = socket(AF_INET, SOCK_DGRAM, 0), one = 1, rcvbuf = 1 << 20;
	struct sockaddr_in a;

	if (fd < 0) {
		perror("socket");
		return -1;
	}
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_ANY);
	a.sin_port = htons((uint16_t)port);
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)) < 0) {
		fprintf(stderr, "pruddp: cannot bind UDP port %d: %s\n", port, strerror(errno));
		close(fd);
		return -1;
	}
	return fd;
}

static uint32_t frame_words[FRAME_MAX_WORDS];

static int show(pru_t *pru, const config_t *c, const uint8_t *rgb, unsigned *dropped)
{
	size_t n = frame_build(c, rgb, frame_words);

	if (pru_wait_idle(pru, 100) < 0) {
		(*dropped)++;
		return -1;
	}
	return pru_send(pru, frame_words, n);
}

int main(int argc, char **argv)
{
	static const struct option opts[] = {
		{ "config", required_argument, NULL, 'c' },
		{ "test", required_argument, NULL, 't' },
		{ "list-pins", no_argument, NULL, 'L' },
		{ "check", no_argument, NULL, 'K' },
		{ "fake", required_argument, NULL, 'F' },
		{ "exit-after", required_argument, NULL, 'X' },
		{ "verbose", no_argument, NULL, 'v' },
		{ "version", no_argument, NULL, 'V' },
		{ "help", no_argument, NULL, 'h' },
		{ NULL, 0, NULL, 0 },
	};
	const char *cfg_path = DEFAULT_CONFIG, *test = NULL, *fake = NULL, *err = NULL;
	long exit_after = 0;
	int check_only = 0, opt, sock = -1, rc = 1;
	config_t cfg;
	pru_t pru;
	uint8_t *rgb = NULL;
	ddp_state_t ddp;
	unsigned sent = 0, dropped = 0;
	double last_data, last_stats;
	int blanked = 0;
	struct sigaction sa;

	memset(&pru, 0, sizeof(pru));
	pru.fd = -1;
	while ((opt = getopt_long(argc, argv, "c:t:vVh", opts, NULL)) != -1) {
		switch (opt) {
		case 'c': cfg_path = optarg; break;
		case 't': test = optarg; break;
		case 'L': list_pins(); return 0;
		case 'K': check_only = 1; break;
		case 'F': fake = optarg; break;
		case 'X': exit_after = strtol(optarg, NULL, 10); break;
		case 'v': verbose++; break;
		case 'V': printf("pruddp %s\n", PRUDDP_VERSION_STR); return 0;
		case 'h': usage(); return 0;
		default: usage(); return 2;
		}
	}

	config_defaults(&cfg);
	if (config_load(&cfg, cfg_path) < 0)
		return 2;
	if (test) {
		const char *e2 = NULL;
		char line[64];
		snprintf(line, sizeof(line), "test = %s", test);
		if (config_line(&cfg, line, &e2) < 0) {
			fprintf(stderr, "pruddp: --test: %s\n", e2);
			return 2;
		}
	}
	if (config_finish(&cfg, &err) < 0) {
		fprintf(stderr, "%s: %s\n", cfg_path, err);
		return 2;
	}
	if (cfg.test[0] && !pattern_valid(cfg.test)) {
		fprintf(stderr, "pruddp: unknown test pattern '%s'\n", cfg.test);
		return 2;
	}
	for (int s = 0; s < cfg.nout; s++)
		logmsg(1, "output %d: %s (R30 bit %d) %d pixels %s, DDP pixels %d-%d", s,
		       cfg.out[s].pin, cfg.out[s].r30_bit, cfg.out[s].pixels, cfg.out[s].order,
		       cfg.out[s].start, cfg.out[s].start + cfg.out[s].pixels - 1);
	if (check_only) {
		int audio = 0;
		for (int s = 0; s < cfg.nout; s++)
			audio |= cfg.out[s].hdmi_audio;
		printf("%s: OK, %d outputs, %d pixels\n", cfg_path, cfg.nout, cfg.total_pixels);
		printf("needs-hdmi-audio-off: %s\n", audio ? "yes" : "no");
		return 0;
	}

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_signal;
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);

	if (!fake) {
		for (int s = 0; s < cfg.nout; s++) {
			if (pin_set_pruout(cfg.out[s].pin, "/sys/devices/platform/ocp") < 0) {
				if (cfg.out[s].hdmi_audio)
					fprintf(stderr, "pruddp: %s is an HDMI audio pin: set "
						"disable_uboot_overlay_audio=1 in /boot/uEnv.txt and reboot\n",
						cfg.out[s].pin);
				return 1;
			}
		}
	}
	if (pru_open(&pru, fake, "/sys/class/remoteproc") < 0)
		goto out;
	if (pru_setup(&pru, &cfg) < 0) {
		fprintf(stderr, "pruddp: bad frame geometry\n");
		goto out;
	}

	rgb = calloc((size_t)cfg.total_pixels, 3);
	if (!rgb) {
		perror("calloc");
		goto out;
	}
	logmsg(0, "pruddp %s: %d outputs, %d pixels, %s", PRUDDP_VERSION_STR, cfg.nout,
	       cfg.total_pixels, cfg.test[0] ? cfg.test : "DDP");

	if (cfg.test[0]) {
		for (unsigned t = 0; !stop_requested; t++) {
			pattern_render(cfg.test, &cfg, rgb, t);
			if (show(&pru, &cfg, rgb, &dropped) == 0)
				sent++;
			if (exit_after && (long)sent >= exit_after)
				break;
			usleep(33000);
		}
		rc = 0;
		goto out;
	}

	sock = open_socket(cfg.ddp_port);
	if (sock < 0)
		goto out;
	memset(&ddp, 0, sizeof(ddp));
	ddp.rgb = rgb;
	ddp.len = (size_t)cfg.total_pixels * 3;
	logmsg(0, "listening for DDP on UDP port %d", cfg.ddp_port);
	last_data = last_stats = now_s();

	while (!stop_requested) {
		struct pollfd pfd = { sock, POLLIN, 0 };
		int pr = poll(&pfd, 1, 100);
		double t = now_s();

		if (pr > 0 && (pfd.revents & POLLIN)) {
			uint8_t pkt[2048];
			ssize_t n = recv(sock, pkt, sizeof(pkt), 0);
			if (n > 0 && ddp_handle(&ddp, pkt, (size_t)n) == DDP_SHOW) {
				last_data = t;
				blanked = 0;
				if (show(&pru, &cfg, rgb, &dropped) == 0)
					sent++;
				if (exit_after && (long)sent >= exit_after)
					break;
			}
		} else if (pr < 0 && errno != EINTR) {
			perror("poll");
			break;
		}
		if (cfg.idle_timeout && !blanked && t - last_data > cfg.idle_timeout) {
			memset(rgb, 0, ddp.len);
			if (show(&pru, &cfg, rgb, &dropped) == 0)
				blanked = 1;
			logmsg(1, "no DDP data for %d s: strips blanked", cfg.idle_timeout);
		}
		if (t - last_stats >= 60.0) {
			logmsg(1, "frames shown %u, dropped %u, PRU frames %u, packets %u, bad %u",
			       sent, dropped, pru_frames_sent(&pru), ddp.packets, ddp.bad);
			last_stats = t;
		}
	}
	rc = 0;
out:
	if (sock >= 0)
		close(sock);
	pru_close(&pru, &cfg, !fake);
	free(rgb);
	return rc;
}
