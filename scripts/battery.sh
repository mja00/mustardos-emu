#!/bin/sh
# Sets the emulated battery while the guest runs.
# Usage: scripts/battery.sh <percent> [--charging|--unplugged]
#   scripts/battery.sh 5               low battery, charger state unchanged
#   scripts/battery.sh 40 --charging   on USB power and charging
set -eu
ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
PERCENT="${1:?usage: $0 <percent> [--charging|--unplugged]}"

case "$PERCENT" in
	'' | *[!0-9]*) printf 'percent must be 0-100\n' >&2; exit 2 ;;
esac
[ "$PERCENT" -le 100 ] || { printf 'percent must be 0-100\n' >&2; exit 2; }

# Roughly the cell's 3.3-4.0 V range from muOS's battery/curve, so voltage readers agree with capacity
VOLTAGE=$(((3300 + PERCENT * 7) * 1000))
CMD="P=/sys/module/test_power/parameters; echo $PERCENT >\$P/battery_capacity; echo $VOLTAGE >\$P/battery_voltage"

case "${2-}" in
	'') ;;
	--charging) CMD="$CMD; echo on >\$P/usb_online; echo charging >\$P/battery_status" ;;
	--unplugged) CMD="$CMD; echo off >\$P/usb_online; echo discharging >\$P/battery_status" ;;
	*) printf 'unknown option: %s\n' "$2" >&2; exit 2 ;;
esac

exec "$ROOT/scripts/guest-sh.py" "$CMD"
