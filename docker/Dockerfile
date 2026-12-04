# Cross toolchain for the guest kernel, SDL2 shim and helper binaries.
FROM debian:trixie-slim
RUN dpkg --add-architecture arm64 && apt-get update && apt-get install -y --no-install-recommends \
      build-essential crossbuild-essential-arm64 bc bison flex libssl-dev libelf-dev cpio kmod make cmake ninja-build \
      pkg-config python3 wget ca-certificates xz-utils git file patch \
      busybox-static:arm64 libasound2-dev:arm64 libpipewire-0.3-dev:arm64 libpulse-dev:arm64 \
      libudev-dev:arm64 \
    && rm -rf /var/lib/apt/lists/*
