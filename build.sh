#!/bin/sh
# Builds everything the emulator boots: out/Image, out/initramfs.cpio.gz and
# the guest payload in out/guest. Needs Docker; nothing is installed on the host.
#   ./build.sh            kernel + SDL + Mesa + guest helpers
#   ./build.sh guest      only the guest helpers and initramfs (fast)
#   ./build.sh mesa       guest Mesa for GPU=virgl, then the initramfs
#   ./build.sh qemu       patched QEMU with faster SD card I/O; built on the host, not in Docker
set -eu
ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
RUN="$ROOT/scripts/docker-run.sh"

case "${1:-all}" in
	all)
		"$RUN" sh scripts/build-kernel.sh
		"$RUN" sh scripts/build-sdl.sh
		"$RUN" sh scripts/build-mesa.sh
		"$RUN" sh scripts/build-guest.sh
		;;
	kernel) "$RUN" sh scripts/build-kernel.sh ;;
	sdl) "$RUN" sh scripts/build-sdl.sh && "$RUN" sh scripts/build-guest.sh ;;
	mesa) "$RUN" sh scripts/build-mesa.sh && "$RUN" sh scripts/build-guest.sh ;;
	guest) "$RUN" sh scripts/build-guest.sh ;;
	qemu) "$ROOT/scripts/build-qemu.sh" ;;
	*)
		printf 'usage: %s [all|kernel|sdl|mesa|guest|qemu]\n' "$0" >&2
		exit 2
		;;
esac
