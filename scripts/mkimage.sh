#!/bin/sh
# Creates the emulator SD card from a MustardOS RG35XX H release image.
# Usage: scripts/mkimage.sh <MustardOS_RG35XX-H_*.img[.gz]> [size, default 16G]
#
# The card is grown to a power of two (QEMU's SD card model requires it) and the
# GPT backup header moved to the new end; muOS expands the ROMS partition into
# the free space on first boot, just as on a real card.
set -eu
ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
SRC="${1:?usage: $0 <firmware.img[.gz]> [size]}"
SIZE="${2:-16G}"
OUT="${SDCARD:-${STATE:-$ROOT/state}/sdcard.img}"

mkdir -p "$(dirname "$OUT")"
[ -e "$OUT" ] && { printf '%s already exists; delete it to start from a fresh card\n' "$OUT" >&2; exit 1; }

case "$SRC" in
	*.gz) gzip -dc "$SRC" >"$OUT.part" ;;
	*) cp --sparse=always "$SRC" "$OUT.part" ;;
esac

truncate -s "$SIZE" "$OUT.part"
BYTES=$(stat -c %s "$OUT.part")
[ $((BYTES & (BYTES - 1))) -eq 0 ] || { printf 'size %s is not a power of two\n' "$SIZE" >&2; rm -f "$OUT.part"; exit 1; }

sfdisk --quiet --relocate gpt-bak-std "$OUT.part"
# An overlay (and its snapshots) from an older card would corrupt the new one
rm -f "${OUT%.img}.qcow2"
mv "$OUT.part" "$OUT"
printf 'Created %s\n' "$OUT"
