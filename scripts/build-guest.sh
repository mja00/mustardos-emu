#!/bin/sh
# Builds the guest helpers and packs the initramfs into out/initramfs.cpio.gz.
# Runs in the build container after build-sdl.sh.
set -eu
CC=aarch64-linux-gnu-gcc

mkdir -p out/guest
$CC -O2 -Wall -Wextra -static -o out/guest/emu-inputd guest/emu-inputd.c
aarch64-linux-gnu-strip out/guest/emu-inputd
cp guest/emu-agent.sh guest/S75bluetooth.sh out/guest/

[ -f out/guest/libSDL2-2.0.so.0.2800.5 ] || { echo "run build-sdl.sh first" >&2; exit 1; }

STAGE=build/initramfs
rm -rf "$STAGE"
mkdir -p "$STAGE/bin" "$STAGE/dev" "$STAGE/proc" "$STAGE/sys" "$STAGE/emu"
cp /bin/busybox "$STAGE/bin/busybox"
cp initramfs/init "$STAGE/init"
chmod 755 "$STAGE/init"
cp out/guest/* "$STAGE/emu/"
(cd "$STAGE" && find . | cpio -o -H newc --quiet | gzip -9) >out/initramfs.cpio.gz
printf 'Built out/initramfs.cpio.gz\n'
