#!/bin/sh
# Emulator stand-in for muOS's S75bluetooth.sh, bind-mounted over it at boot.
# There is no Bluetooth or Wi-Fi chip, and the real script waits ~13 s for both to time out
# before muOS starts its frontend; this reports Bluetooth unavailable straight away.
BT_STATE="${MUOS_RUN_DIR:-/run/muos}/bluetooth_state"

case "${1:-}" in
	start | restart)
		mkdir -p "${BT_STATE%/*}"
		printf 'unavailable\n' >"$BT_STATE"
		;;
	stop) rm -f "$BT_STATE" ;;
	*)
		printf "Usage: %s {start|stop|restart}\n" "$0" >&2
		exit 1
		;;
esac
