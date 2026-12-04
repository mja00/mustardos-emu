#!/bin/sh
# Keeps emulator-only runtime state in place after muOS has mounted its tmpfs dirs.
# /etc/resolv.conf links into /tmp, which is empty on every boot, and the
# Wi-Fi scripts that normally fill it never run without a wlan0.
while :; do
	if [ -d /sys/class/net/eth0 ] && ! grep -qs '^nameserver' /tmp/resolv.conf; then
		printf 'nameserver 10.0.2.3\n' >/tmp/resolv.conf
	fi
	sleep 5
done
