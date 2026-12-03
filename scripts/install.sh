#!/bin/bash
# pruddp installer for a BeagleBone Black running a BeagleBoard.org Debian image.
# SPDX-License-Identifier: MIT
#
# Usage (from the pruddp source folder, on the BBB):
#   sudo ./scripts/install.sh            build, test, install, enable the service
#   sudo ./scripts/install.sh --no-apt   skip apt (build tools already installed)
#
# What it changes (undo: sudo ./scripts/uninstall.sh):
#   apt packages   build-essential binutils-pru            (unless --no-apt)
#   files          /usr/local/sbin/pruddp
#                  /lib/firmware/pruddp-pru0.elf
#                  /etc/systemd/system/pruddp.service
#                  /etc/pruddp.conf                        (only if it does not exist)
#   /boot/uEnv.txt disable_uboot_overlay_audio=1, ONLY if /etc/pruddp.conf uses an
#                  HDMI-audio pin (P9_31 P9_29 P9_28 P9_25); the old file is kept as
#                  /boot/uEnv.txt.pruddp-backup-<date> and a reboot is needed
#   service        pruddp.service enabled and started (after the reboot if needed)
set -euo pipefail

APT=1
for a in "$@"; do
	case "$a" in
	--no-apt) APT=0 ;;
	-h|--help) sed -n '2,20p' "$0"; exit 0 ;;
	*) echo "unknown option: $a" >&2; exit 2 ;;
	esac
done

[ "$(id -u)" -eq 0 ] || { echo "run as root: sudo $0" >&2; exit 1; }
cd "$(dirname "$0")/.."
[ -f src/main.c ] || { echo "run from the pruddp source folder" >&2; exit 1; }

say() { printf '\n== %s\n' "$*"; }

model=$(tr -d '\0' < /proc/device-tree/model 2>/dev/null || true)
case "$model" in
*BeagleBone*) echo "board: $model" ;;
*) echo "this is not a BeagleBone ($model)" >&2; exit 1 ;;
esac
ls /sys/class/remoteproc/*/name >/dev/null 2>&1 || { echo "no remoteproc devices: is pru_rproc loaded?" >&2; exit 1; }
grep -qx '4a334000.pru' /sys/class/remoteproc/*/name || { echo "PRU0 (4a334000.pru) not found under /sys/class/remoteproc" >&2; exit 1; }
[ -d /sys/devices/platform/ocp/ocp:P9_30_pinmux ] || {
	echo "cape-universal pinmux helpers missing: set enable_uboot_cape_universal=1 in /boot/uEnv.txt and reboot" >&2
	exit 1
}

if [ "$APT" -eq 1 ]; then
	say "installing build tools (build-essential binutils-pru)"
	apt-get update
	apt-get install -y build-essential binutils-pru
fi

say "building"
make clean
make
say "unit tests"
make test

say "installing files"
systemctl stop pruddp 2>/dev/null || true
make install

say "checking /etc/pruddp.conf"
check=$(/usr/local/sbin/pruddp --check -c /etc/pruddp.conf)
echo "$check"
reboot_needed=0
if echo "$check" | grep -q '^needs-hdmi-audio-off: yes'; then
	if grep -Eq '^[[:space:]]*disable_uboot_overlay_audio=1' /boot/uEnv.txt; then
		echo "/boot/uEnv.txt already has disable_uboot_overlay_audio=1"
	else
		backup="/boot/uEnv.txt.pruddp-backup-$(date +%Y%m%d-%H%M%S)"
		cp -p /boot/uEnv.txt "$backup"
		if grep -Eq '^[[:space:]]*#[[:space:]]*disable_uboot_overlay_audio=1' /boot/uEnv.txt; then
			sed -i -E 's/^[[:space:]]*#[[:space:]]*(disable_uboot_overlay_audio=1)/\1/' /boot/uEnv.txt
		else
			echo 'disable_uboot_overlay_audio=1' >> /boot/uEnv.txt
		fi
		echo "HDMI audio turned off in /boot/uEnv.txt (backup: $backup)"
		reboot_needed=1
	fi
fi

say "service"
systemctl daemon-reload
systemctl enable pruddp
if [ "$reboot_needed" -eq 1 ]; then
	echo "REBOOT NEEDED: run 'sudo reboot'; pruddp starts by itself afterwards."
else
	systemctl restart pruddp
	sleep 2
	systemctl --no-pager --lines=8 status pruddp || true
fi

say "done"
echo "test the wiring:   sudo systemctl stop pruddp && sudo pruddp --test rainbow"
echo "logs:              journalctl -u pruddp -f"
