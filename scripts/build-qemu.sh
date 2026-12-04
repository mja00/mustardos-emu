#!/bin/sh
# Builds a patched qemu-system-aarch64 into build/qemu, which scripts/run.sh then prefers.
# Runs on the host, not in Docker, so the binary links against the host's SDL, PipeWire and
# PulseAudio. Needs meson, ninja and the development headers QEMU's configure asks for.
set -eu
ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
VER=11.1.3
# Signed by the QEMU release key (Michael Roth, CEAC C9E1 5534 EBAB B82D 3FA0 3353 C9CE F108 B584)
SHA256=5a8289c7940dc77d3873c81a6c29ba3afe1446fc9d36e77fa1658cdbecb84b22
TARBALL="$ROOT/build/src/qemu-$VER.tar.xz"
SRC="$ROOT/build/src/qemu-$VER"
OBJ="$ROOT/build/qemu"

mkdir -p "$ROOT/build/src"
[ -f "$TARBALL" ] || curl -fsSL -o "$TARBALL" "https://download.qemu.org/qemu-$VER.tar.xz"
printf '%s  %s\n' "$SHA256" "$TARBALL" | sha256sum -c --quiet

# A fresh tree each time, so patches always apply to pristine sources
rm -rf "$SRC"
tar -C "$ROOT/build/src" -xf "$TARBALL"
for PATCH in "$ROOT"/qemu/*.patch; do
	patch -d "$SRC" -p1 --quiet <"$PATCH"
done

rm -rf "$OBJ"
mkdir -p "$OBJ"
cd "$OBJ"
"$SRC/configure" --target-list=aarch64-softmmu --disable-docs --disable-tools \
	--enable-sdl --enable-pa --enable-pipewire --enable-alsa --enable-slirp --enable-virtfs >/dev/null
ninja qemu-system-aarch64 >/dev/null
printf 'Built %s/qemu-system-aarch64 (%s)\n' "$OBJ" "$("$OBJ/qemu-system-aarch64" --version | head -n 1)"
