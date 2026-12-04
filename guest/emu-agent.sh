#!/bin/sh
# Keeps emulator-only runtime state in place after muOS has mounted its tmpfs dirs,
# and streams muOS logs to the host (state/guest.log through /dev/hvc1).
CONF=/opt/muos/config
LOG_DIR=/opt/muos/log
LOG_CONSOLE=/dev/hvc1
FIRST_BOOT_DONE=/opt/emu/.first-boot-done

# Only once, so turning either setting off in muOS sticks across reboots
if [ ! -e "$FIRST_BOOT_DONE" ]; then
	printf '1' >"$CONF/web/sshd"
	printf '1' >"$CONF/system/debug_mode"
	touch "$FIRST_BOOT_DONE"
fi

FOLLOWED=" "
SERVICES_STARTED=0
while :; do
	# /etc/resolv.conf links into /tmp, which is empty on every boot, and the
	# Wi-Fi scripts that normally fill it never run without a wlan0.
	if [ -d /sys/class/net/eth0 ] && ! grep -qs '^nameserver' /tmp/resolv.conf; then
		printf 'nameserver 10.0.2.3\n' >/tmp/resolv.conf
	fi

	# muOS starts its web services (SSH included) from the Wi-Fi connect hook, which never fires here
	if [ "$SERVICES_STARTED" = 0 ] && [ -d /sys/class/net/eth0 ] && pidof muxfrontend >/dev/null; then
		/opt/muos/script/web/service.sh >/dev/null 2>&1 &
		SERVICES_STARTED=1
	fi

	# mulog starts a new file per module and day, and muOS clears them at boot, so follow by inode.
	# Paths stay off tail's command line: muOS finds its frontend with pgrep -f muxfrontend.
	if [ -c "$LOG_CONSOLE" ]; then
		ls -i "$LOG_DIR" >/tmp/.emu-logs 2>/dev/null
		while read -r INODE NAME; do
			case "$NAME" in *.log) ;; *) continue ;; esac
			case "$FOLLOWED" in *" $INODE "*) continue ;; esac
			FOLLOWED="$FOLLOWED$INODE "
			tail -n +1 -f <"$LOG_DIR/$NAME" >"$LOG_CONSOLE" 2>/dev/null &
		done </tmp/.emu-logs
	fi
	sleep 5
done
