#!/bin/sh
# Builds the guest libSDL2 (upstream 2.28.5, the version muOS ships, plus the
# muosfb driver) into out/guest/libSDL2-2.0.so.0.2800.5. KMSDRM with GLES takes over from
# muosfb when the guest boots with emu.gpu=virgl. Runs in the build container.
# VERBOSE=1 shows the compile output instead of only its tail on failure.
set -eu
SDL_VER=2.28.5
SRC="build/src/SDL2-$SDL_VER"
OBJ="build/sdl2"

mkdir -p build/src out/guest
# Re-extract when the patch changes, since it cannot be applied on top of an older version of itself
PATCH_SUM=$(sha256sum sdl/muosfb.patch | cut -d' ' -f1)
if [ -d "$SRC" ] && [ "$(cat "$SRC/.muosfb-applied" 2>/dev/null)" != "$PATCH_SUM" ]; then
	rm -rf "$SRC"
fi
if [ ! -d "$SRC" ]; then
	[ -f "build/src/SDL2-$SDL_VER.tar.gz" ] ||
		wget -q -O "build/src/SDL2-$SDL_VER.tar.gz" "https://github.com/libsdl-org/SDL/releases/download/release-$SDL_VER/SDL2-$SDL_VER.tar.gz"
	tar -C build/src -xzf "build/src/SDL2-$SDL_VER.tar.gz"
	patch -d "$SRC" -p1 <sdl/muosfb.patch
	printf '%s\n' "$PATCH_SUM" >"$SRC/.muosfb-applied"
fi
cp sdl/SDL_muosfb.c "$SRC/src/video/dummy/SDL_muosfb.c"

export PKG_CONFIG_LIBDIR=/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig
cmake -S "$SRC" -B "$OBJ" -G Ninja \
	-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
	-DCMAKE_C_COMPILER=aarch64-linux-gnu-gcc -DCMAKE_CXX_COMPILER=aarch64-linux-gnu-g++ \
	-DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS="-mcpu=cortex-a53 -Wno-error=incompatible-pointer-types" \
	-DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST=OFF \
	-DSDL_DUMMYVIDEO=ON -DSDL_OFFSCREEN=OFF -DSDL_X11=OFF -DSDL_WAYLAND=OFF \
	-DSDL_KMSDRM=ON -DSDL_KMSDRM_SHARED=ON \
	-DSDL_OPENGL=OFF -DSDL_OPENGLES=ON -DSDL_VULKAN=OFF -DSDL_RPI=OFF -DSDL_VIVANTE=OFF \
	-DSDL_ALSA=ON -DSDL_ALSA_SHARED=ON -DSDL_PIPEWIRE=ON -DSDL_PIPEWIRE_SHARED=ON \
	-DSDL_PULSEAUDIO=ON -DSDL_PULSEAUDIO_SHARED=ON -DSDL_JACK=OFF -DSDL_SNDIO=OFF \
	-DSDL_LIBUDEV=ON >/dev/null
if [ -n "${VERBOSE-}" ]; then
	cmake --build "$OBJ"
else
	cmake --build "$OBJ" >"$OBJ/build.log" 2>&1 || { tail -40 "$OBJ/build.log" >&2; exit 1; }
fi
cp -L "$OBJ/libSDL2-2.0.so.0" "out/guest/libSDL2-2.0.so.0.2800.5"
aarch64-linux-gnu-strip out/guest/libSDL2-2.0.so.0.2800.5
printf 'Built out/guest/libSDL2-2.0.so.0.2800.5\n'
