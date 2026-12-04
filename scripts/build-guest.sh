#!/bin/sh
# Builds the guest helpers and packs the initramfs into out/initramfs.cpio.gz.
# Runs in the build container after build-sdl.sh.
set -eu
CC=aarch64-linux-gnu-gcc

mkdir -p out/guest
$CC -O2 -Wall -Wextra -static -o out/guest/emu-inputd guest/emu-inputd.c
$CC -O2 -Wall -Wextra -static -o out/guest/emu-shot guest/emu-shot.c
aarch64-linux-gnu-strip out/guest/emu-inputd out/guest/emu-shot
cp guest/emu-agent.sh guest/S75bluetooth.sh out/guest/

[ -f out/guest/libSDL2-2.0.so.0.2800.5 ] || { echo "run build-sdl.sh first" >&2; exit 1; }
[ -f out/guest/gpu/libEGL.so.1 ] || { echo "run build-mesa.sh first" >&2; exit 1; }

$CC -O2 -Wall -Wextra -o out/guest/gltest guest/gltest.c \
	-Ibuild/sdl2/include -Ibuild/sdl2/include/SDL2 -Ibuild/sdl2/include-config-release/SDL2 \
	-Ibuild/mesa-install/usr/include \
	-Lbuild/sdl2 -Lbuild/mesa-install/usr/lib -Wl,-rpath-link,build/mesa-install/usr/lib -lSDL2-2.0 -lGLESv2 -lm
aarch64-linux-gnu-strip out/guest/gltest

STAGE=build/initramfs
rm -rf "$STAGE"
mkdir -p "$STAGE/bin" "$STAGE/dev" "$STAGE/proc" "$STAGE/sys" "$STAGE/emu"
cp /bin/busybox "$STAGE/bin/busybox"
cp initramfs/init "$STAGE/init"
chmod 755 "$STAGE/init"
find out/guest -maxdepth 1 -type f -exec cp {} "$STAGE/emu/" \;
# Kept apart from /emu, which init copies to the card on every boot; GPU mode loads it into RAM instead
cp -a out/guest/gpu "$STAGE/emu-gpu"
cp out/guest/libSDL2-2.0.so.0.2800.5 "$STAGE/emu-gpu/"
(cd "$STAGE" && find . | cpio -o -H newc --quiet | gzip -9) >out/initramfs.cpio.gz
printf 'Built out/initramfs.cpio.gz\n'
