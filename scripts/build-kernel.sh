#!/bin/sh
# Builds the guest kernel (arm64 defconfig + kernel/emu.config) into out/Image.
# Runs inside the build container; see scripts/docker-run.sh. VERBOSE=1 shows the build output.
set -eu
KVER="${KVER:-6.12.120}"
SRC="build/src/linux-$KVER"
OBJ="build/linux"
LOG=/dev/null
[ -n "${VERBOSE-}" ] && LOG=/dev/stdout

mkdir -p build/src out "$OBJ"
if [ ! -d "$SRC" ]; then
	wget -q -O "build/src/linux-$KVER.tar.xz" "https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-$KVER.tar.xz"
	tar -C build/src -xf "build/src/linux-$KVER.tar.xz"
fi

for PATCH in kernel/*.patch; do
	STAMP="$SRC/.applied-$(basename "$PATCH")"
	[ -f "$STAMP" ] && continue
	patch -d "$SRC" -p1 <"$PATCH" >/dev/null
	touch "$STAMP"
done

make -C "$SRC" O="$PWD/$OBJ" defconfig >/dev/null
"$SRC/scripts/kconfig/merge_config.sh" -m -O "$OBJ" "$OBJ/.config" kernel/emu.config >/dev/null
make -C "$SRC" O="$PWD/$OBJ" olddefconfig >/dev/null

# Fail loudly if a fragment option was dropped by Kconfig dependencies
grep -E '^CONFIG_[A-Z0-9_]+=y' kernel/emu.config | while IFS= read -r OPT; do
	grep -qx "$OPT" "$OBJ/.config" || { printf 'kernel option not applied: %s\n' "$OPT" >&2; exit 1; }
done || exit 1

make -C "$SRC" O="$PWD/$OBJ" -j"$(nproc)" Image >"$LOG"
cp "$OBJ/arch/arm64/boot/Image" out/Image
printf 'Built out/Image (%s)\n' "$(cat "$OBJ/include/config/kernel.release")"
