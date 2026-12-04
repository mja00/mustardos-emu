#!/bin/sh
# Saves and restores whole-VM snapshots of a running emulator (stored in the qcow2 card overlay).
# Usage: scripts/snapshot.sh save|load|delete <name>
#        scripts/snapshot.sh list
set -eu
ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
QMP="$ROOT/scripts/qmp.py"
GUEST="$ROOT/scripts/guest-sh.py"

usage() {
	printf 'usage: %s save|load|delete <name> | list\n' "$0" >&2
	exit 2
}

# HMP reports failures as text rather than a QMP error
hmp() {
	OUT=$("$QMP" hmp "$1")
	[ -z "$OUT" ] || printf '%s\n' "$OUT"
	case "$OUT" in
		*rror*) return 1 ;;
	esac
}

# QEMU refuses to snapshot while the 9p share is mounted, as its open files cannot be migrated
remount_share() {
	"$GUEST" 'mountpoint -q /mnt/host || mount -t 9p -o trans=virtio,version=9p2000.L,msize=262144 hostshare /mnt/host' >/dev/null
}

case "${1-}" in
	save)
		NAME="${2:-}"
		[ -n "$NAME" ] || usage
		"$GUEST" 'sync; umount /mnt/host' || {
			printf 'could not unmount /mnt/host in the guest; close anything using it and retry\n' >&2
			exit 1
		}
		STATUS=0
		hmp "savevm $NAME" || STATUS=$?
		remount_share
		[ "$STATUS" -eq 0 ] && printf 'Saved snapshot %s\n' "$NAME"
		exit "$STATUS"
		;;
	load)
		NAME="${2:-}"
		[ -n "$NAME" ] || usage
		hmp "loadvm $NAME"
		remount_share
		printf 'Restored snapshot %s\n' "$NAME"
		;;
	delete)
		NAME="${2:-}"
		[ -n "$NAME" ] || usage
		hmp "delvm $NAME"
		;;
	list) hmp "info snapshots" ;;
	*) usage ;;
esac
