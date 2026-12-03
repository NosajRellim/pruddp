# pruddp - SPDX-License-Identifier: MIT
#
#   make                 daemon (build/pruddp) + PRU firmware (build/pruddp-pru0.elf)
#   make test            unit tests on the build host, no hardware
#   make simtest         run the PRU firmware in tests/prusim.py, check the waveform
#   make e2etest         DDP packets -> pruddp --fake -> simulated PRU -> pixels
#   make check           all three
#   sudo make install    /usr/local/sbin, /lib/firmware, /etc, systemd unit
#
# Firmware build needs GNU binutils for the PRU (Debian/BeagleBoard package
# binutils-pru) and a C preprocessor; set PRU_CROSS if the tools are elsewhere.

CC         ?= cc
CFLAGS     ?= -O2 -g
CFLAGS     += -std=c11 -Wall -Wextra -Wshadow
CPPFLAGS   += -D_DEFAULT_SOURCE
PRU_CROSS  ?= pru-
PRU_CPP    ?= cpp
PYTHON     ?= python3
PREFIX     ?= /usr/local
DESTDIR    ?=
FWDIR      ?= /lib/firmware
SYSCONFDIR ?= /etc
UNITDIR    ?= /etc/systemd/system

SRCS := src/main.c src/config.c src/ddp.c src/frame.c src/pins.c src/pru.c src/patterns.c
OBJS := $(SRCS:src/%.c=build/%.o)
HDRS := $(wildcard src/*.h) firmware/shared.h
FW   := build/pruddp-pru0.elf

all: build/pruddp $(FW)

build:
	mkdir -p build

build/%.o: src/%.c $(HDRS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

build/pruddp: $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $(OBJS)

build/pruddp_pru0.s: firmware/pruddp_pru0.S firmware/shared.h | build
	$(PRU_CPP) -x assembler-with-cpp -P -undef -nostdinc -Ifirmware $< -o $@

build/pruddp_pru0.o: build/pruddp_pru0.s
	$(PRU_CROSS)as -o $@ $<

$(FW): build/pruddp_pru0.o firmware/pru0.ld
	$(PRU_CROSS)ld --no-check-sections -T firmware/pru0.ld -o $@ build/pruddp_pru0.o

daemon: build/pruddp
firmware: $(FW)

TEST_SRCS := tests/test_units.c src/config.c src/ddp.c src/frame.c src/pins.c src/patterns.c

build/test_units: $(TEST_SRCS) $(HDRS) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isrc -o $@ $(TEST_SRCS)

test: build/test_units
	./build/test_units

simtest: $(FW)
	$(PYTHON) tests/prusim.py --objdump $(PRU_CROSS)objdump $(FW)

e2etest: build/pruddp $(FW)
	$(PYTHON) tests/e2e.py --objdump $(PRU_CROSS)objdump --pruddp build/pruddp $(FW)

check: test simtest e2etest

install: all
	install -D -m 0755 build/pruddp $(DESTDIR)$(PREFIX)/sbin/pruddp
	install -D -m 0644 $(FW) $(DESTDIR)$(FWDIR)/pruddp-pru0.elf
	install -D -m 0644 systemd/pruddp.service $(DESTDIR)$(UNITDIR)/pruddp.service
	@if [ -e $(DESTDIR)$(SYSCONFDIR)/pruddp.conf ]; then \
		echo "keeping existing $(SYSCONFDIR)/pruddp.conf"; \
	else \
		install -D -m 0644 config/pruddp.conf $(DESTDIR)$(SYSCONFDIR)/pruddp.conf; \
	fi

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/sbin/pruddp $(DESTDIR)$(FWDIR)/pruddp-pru0.elf \
		$(DESTDIR)$(UNITDIR)/pruddp.service

clean:
	rm -rf build

.PHONY: all daemon firmware test simtest e2etest check install uninstall clean
