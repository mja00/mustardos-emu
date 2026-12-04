#!/bin/sh
# Boots the emulated RG35XX H. Usage: scripts/run.sh [--headless] [-- extra qemu args]
#
#   STATE    directory for the SD card and control sockets (default state/)
#   SDCARD   SD card image (default $STATE/sdcard.img, created by scripts/mkimage.sh); the
#            guest writes to a qcow2 overlay next to it, which also holds snapshots
#   SHARE    host directory mounted in the guest at /mnt/host (default share/)
#   SSH_PORT host port forwarded to guest port 22 (default 2222)
#   PAD      host evdev gamepad to pass through, e.g. /dev/input/by-id/...-event-joystick
#   SMP/MEM  CPU count and RAM in MiB (default 4 and 1024, as on the device)
#   AUDIO    QEMU audio backend: pa, pipewire, alsa or none (default pa when a sound server runs)
#   GPU      virgl: OpenGL ES through the host GPU (virtio-gpu-gl + Mesa in the guest); snapshots
#            don't work in this mode. Unset: software rendering to the framebuffer
#   EXTRA_APPEND  extra guest kernel command line arguments
#   QEMU     emulator binary (default build/qemu/qemu-system-aarch64 from scripts/build-qemu.sh
#            if built, else qemu-system-aarch64 on PATH)
set -eu
ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)

if [ -z "${QEMU-}" ]; then
	QEMU=qemu-system-aarch64
	[ -x "$ROOT/build/qemu/qemu-system-aarch64" ] && QEMU="$ROOT/build/qemu/qemu-system-aarch64"
fi

STATE="${STATE:-$ROOT/state}"
SDCARD="${SDCARD:-$STATE/sdcard.img}"
SHARE="${SHARE:-$ROOT/share}"
SSH_PORT="${SSH_PORT:-2222}"
SMP="${SMP:-4}"
MEM="${MEM:-1024}"
HEADLESS=""

while [ $# -gt 0 ]; do
	case "$1" in
		--headless) HEADLESS=1 ;;
		--) shift; break ;;
		*) printf 'unknown option: %s\n' "$1" >&2; exit 2 ;;
	esac
	shift
done

case "${GPU-}" in
	"")
		GPU_DEVICE=virtio-gpu-pci GPU_APPEND=""
		DISPLAY_ARGS="-display sdl,show-cursor=on"
		[ -n "$HEADLESS" ] && DISPLAY_ARGS="-display none"
		;;
	virgl)
		GPU_DEVICE=virtio-gpu-gl-pci GPU_APPEND="emu.gpu=virgl"
		DISPLAY_ARGS="-display sdl,gl=on,show-cursor=on"
		# virgl needs a host GL context even without a window
		[ -n "$HEADLESS" ] && DISPLAY_ARGS="-display egl-headless"
		;;
	*) printf 'unknown GPU mode: %s (expected virgl or unset)\n' "$GPU" >&2; exit 2 ;;
esac

for F in "$ROOT/out/Image" "$ROOT/out/initramfs.cpio.gz" "$SDCARD"; do
	[ -f "$F" ] || { printf 'missing %s; run ./build.sh and scripts/mkimage.sh first\n' "$F" >&2; exit 1; }
done
mkdir -p "$SHARE" "$STATE"

# Snapshots need qcow2, so the raw card stays as the overlay's read-only base
OVERLAY="${SDCARD%.img}.qcow2"
if [ ! -f "$OVERLAY" ]; then
	qemu-img create -q -f qcow2 -b "$SDCARD" -F raw "$OVERLAY"
fi

PAD_ARGS=""
[ -n "${PAD-}" ] && PAD_ARGS="-device virtio-input-host-pci,evdev=$PAD"

if [ -z "${AUDIO-}" ]; then
	AUDIO=none
	pactl info >/dev/null 2>&1 && AUDIO=pa
fi
AUDIO_ARGS="-audiodev $AUDIO,id=snd0"

# A healthy, unplugged battery; change at runtime under /sys/module/test_power/parameters
BATTERY_ARGS="test_power.battery_capacity=90 test_power.battery_voltage=3940000 test_power.ac_online=off test_power.usb_online=off"

# shellcheck disable=SC2086
exec "$QEMU" \
	-name "MustardOS RG35XX H" \
	-M virt -cpu cortex-a53 -smp "$SMP" -m "$MEM" \
	-kernel "$ROOT/out/Image" -initrd "$ROOT/out/initramfs.cpio.gz" \
	-append "console=ttyAMA0 loglevel=4 snum=MUOSEMU0001 $BATTERY_ARGS $GPU_APPEND ${EXTRA_APPEND-}" \
	-device sdhci-pci -drive if=none,id=sd0,file="$OVERLAY",format=qcow2 -device sd-card,drive=sd0 \
	-device "$GPU_DEVICE",xres=640,yres=480 $DISPLAY_ARGS \
	-device virtio-keyboard-pci $PAD_ARGS \
	-netdev user,id=net0,hostfwd=tcp::"$SSH_PORT"-:22 -device virtio-net-pci,netdev=net0,romfile= \
	-virtfs local,path="$SHARE",mount_tag=hostshare,security_model=none,id=hostshare \
	$AUDIO_ARGS -device intel-hda,addr=0x10 -device hda-output,audiodev=snd0 \
	-device virtio-rng-pci \
	-device virtio-serial-pci -chardev socket,id=dbgcon,path="$STATE/console.sock",server=on,wait=off \
	-device virtconsole,chardev=dbgcon \
	-chardev file,id=guestlog,path="$STATE/guest.log" -device virtconsole,chardev=guestlog \
	-qmp unix:"$STATE/qmp.sock",server=on,wait=off \
	-serial mon:stdio \
	"$@"
