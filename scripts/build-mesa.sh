#!/bin/sh
# Builds guest Mesa (EGL, GBM, GLES1/2, virgl gallium driver) into out/guest/gpu, the
# libraries that stand in for the Mali blob when run.sh is started with GPU=virgl.
# Runs in the build container. VERBOSE=1 shows the compile output instead of only its tail on failure.
set -eu
MESA_VER=26.3.1
MESA_SHA256=4e4e438eac7b840a9383988cbb7c08dad8041da544b9319fc26d319fa7348961
SRC="build/src/mesa-$MESA_VER"
OBJ="build/mesa"
STAGE="build/mesa-install"
OUT="out/guest/gpu"

mkdir -p build/src
if [ ! -d "$SRC" ]; then
	TARBALL="build/src/mesa-$MESA_VER.tar.xz"
	wget -q -O "$TARBALL" "https://archive.mesa3d.org/mesa-$MESA_VER.tar.xz"
	printf '%s  %s\n' "$MESA_SHA256" "$TARBALL" | sha256sum -c --quiet
	tar -C build/src -xf "$TARBALL"
fi

CROSS=build/mesa-cross.ini
cat >"$CROSS" <<'EOF'
[binaries]
c = 'aarch64-linux-gnu-gcc'
cpp = 'aarch64-linux-gnu-g++'
ar = 'aarch64-linux-gnu-ar'
strip = 'aarch64-linux-gnu-strip'
pkg-config = 'pkg-config'

[properties]
pkg_config_libdir = ['/usr/lib/aarch64-linux-gnu/pkgconfig', '/usr/share/pkgconfig']

[built-in options]
c_args = ['-mcpu=cortex-a53']
cpp_args = ['-mcpu=cortex-a53']
# The guest's libstdc++ comes from GCC 13; linking ours in avoids needing newer GLIBCXX symbols
cpp_link_args = ['-static-libstdc++', '-static-libgcc']
c_link_args = ['-static-libgcc']

[host_machine]
system = 'linux'
cpu_family = 'aarch64'
cpu = 'cortex-a53'
endian = 'little'
EOF

LOG="$OBJ.log"
[ -n "${VERBOSE-}" ] && LOG=/dev/stdout
if [ ! -f "$OBJ/build.ninja" ]; then
	meson setup "$OBJ" "$SRC" --cross-file "$CROSS" --prefix=/usr --libdir=lib \
		--buildtype=release -Db_ndebug=true \
		-Dplatforms= -Dgallium-drivers=virgl -Dvulkan-drivers= \
		-Degl=enabled -Dgbm=enabled -Dgles1=enabled -Dgles2=enabled -Dopengl=true \
		-Dglx=disabled -Dglvnd=disabled -Dllvm=disabled -Dgallium-va=disabled \
		-Dvalgrind=disabled -Dlibunwind=disabled -Dlmsensors=disabled -Dzstd=disabled \
		-Dexpat=enabled -Dbuild-tests=false -Dtools= >"$LOG" 2>&1 || { tail -40 "$LOG" >&2; exit 1; }
fi
ninja -C "$OBJ" >>"$LOG" 2>&1 || { tail -40 "$LOG" >&2; exit 1; }

rm -rf "$STAGE" "$OUT"
DESTDIR="$PWD/$STAGE" meson install -C "$OBJ" --no-rebuild --strip >>"$LOG" 2>&1 || { tail -40 "$LOG" >&2; exit 1; }

# Only the runtime libraries, laid out to overlay the guest's /usr/lib
mkdir -p "$OUT"
DEST="$PWD/$OUT"
(cd "$STAGE/usr/lib" && find . \( -name '*.so.*' -o -path './dri/*' -o -path './gbm/*' -o -name 'libgallium*.so' \) -print |
	cpio -pdm --quiet "$DEST")
# The device's libmali answers to the unversioned names too, and its SDL2 and some ports dlopen those
for LIB in libEGL.so.1 libGLESv2.so.2 libGLESv1_CM.so.1 libgbm.so.1; do
	ln -sf "$LIB" "$OUT/${LIB%.so.*}.so"
done
printf 'Built %s (Mesa %s, %s)\n' "$OUT" "$MESA_VER" "$(du -sh "$OUT" | cut -f1)"
