#!/bin/sh
# Runs a command inside the cross-build container with the repo mounted at /emu.
set -eu
ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
IMAGE=mustardos-emu-build

docker image inspect "$IMAGE" >/dev/null 2>&1 || docker build -q -t "$IMAGE" "$ROOT/docker" >/dev/null

exec docker run --rm -u "$(id -u):$(id -g)" -v "$ROOT:/emu" -w /emu -e HOME=/tmp \
	-e KBUILD_BUILD_USER=muos-emu -e KBUILD_BUILD_HOST=docker \
	-e CROSS_COMPILE=aarch64-linux-gnu- -e ARCH=arm64 "$IMAGE" "$@"
