#!/bin/bash
# pruddp uninstaller. SPDX-License-Identifier: MIT
#
# Usage (on the BBB):
#   sudo ./scripts/uninstall.sh                  stop + remove pruddp, keep /etc/pruddp.conf
#   sudo ./scripts/uninstall.sh --purge          also remove /etc/pruddp.conf
#   sudo ./scripts/uninstall.sh --restore-uenv   also put back the newest
#                                                /boot/uEnv.txt.pruddp-backup-* (reboot after)
# The apt packages build-essential and binutils-pru are left installed.
set -euo pipefail

PURGE=0
RESTORE=0
for a in "$@"; do
	case "$a" in
	--purge) PURGE=1 ;;
	--restore-uenv) RESTORE=1 ;;
	-h|--help) sed -n '2,10p' "$0"; exit 0 ;;
	*) echo "unknown option: $a" >&2; exit 2 ;;
	esac
done
[ "$(id -u)" -eq 0 ] || { echo "run as root: sudo $0" >&2; exit 1; }

systemctl disable --now pruddp 2>/dev/null || true
for d in /sys/class/remoteproc/remoteproc*; do
	if [ "$(cat "$d/name" 2>/dev/null)" = "4a334000.pru" ] && [ "$(cat "$d/state")" = "running" ] &&
	   [ "$(cat "$d/firmware")" = "pruddp-pru0.elf" ]; then
		echo stop > "$d/state"
		echo "stopped PRU0"
	fi
done
rm -f /usr/local/sbin/pruddp /lib/firmware/pruddp-pru0.elf /etc/systemd/system/pruddp.service
systemctl daemon-reload
echo "removed pruddp files"
if [ "$PURGE" -eq 1 ]; then
	rm -f /etc/pruddp.conf
	echo "removed /etc/pruddp.conf"
fi
if [ "$RESTORE" -eq 1 ]; then
	backup=$(ls -1t /boot/uEnv.txt.pruddp-backup-* 2>/dev/null | head -1 || true)
	if [ -n "$backup" ]; then
		cp -p "$backup" /boot/uEnv.txt
		echo "restored /boot/uEnv.txt from $backup - reboot to apply"
	else
		echo "no /boot/uEnv.txt.pruddp-backup-* found"
	fi
fi
