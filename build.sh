#!/bin/sh
# Builds everything the emulator boots: out/Image, out/initramfs.cpio.gz and
# the guest payload in out/guest. Needs Docker; nothing is installed on the host.
#   ./build.sh            kernel + SDL + guest helpers
#   ./build.sh guest      only the guest helpers and initramfs (fast)
set -eu
ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
RUN="$ROOT/scripts/docker-run.sh"

case "${1:-all}" in
	all)
		"$RUN" sh scripts/build-kernel.sh
		"$RUN" sh scripts/build-sdl.sh
		"$RUN" sh scripts/build-guest.sh
		;;
	kernel) "$RUN" sh scripts/build-kernel.sh ;;
	sdl) "$RUN" sh scripts/build-sdl.sh && "$RUN" sh scripts/build-guest.sh ;;
	guest) "$RUN" sh scripts/build-guest.sh ;;
	*)
		printf 'usage: %s [all|kernel|sdl|guest]\n' "$0" >&2
		exit 2
		;;
esac
