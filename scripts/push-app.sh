#!/bin/sh
# Copies an unpacked app folder into the guest's Applications, replacing any older copy.
# Usage: scripts/push-app.sh <app dir>   (the folder name becomes the app name)
set -eu
ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
SRC="${1:?usage: $0 <app dir>}"
SHARE="${SHARE:-$ROOT/share}"

[ -d "$SRC" ] || { printf '%s is not a directory\n' "$SRC" >&2; exit 1; }
NAME=$(basename -- "$(CDPATH='' cd -- "$SRC" && pwd)")
STAGE="$SHARE/.push/$NAME"

# Staged through the host share, which the guest already mounts at /mnt/host
rm -rf "$STAGE"
mkdir -p "$SHARE/.push"
cp -R "$SRC" "$STAGE"

DEST="/mnt/mmc/MUOS/application/$NAME"
"$ROOT/scripts/guest-sh.py" "rm -rf '$DEST' && cp -R '/mnt/host/.push/$NAME' '$DEST' && sync"
rm -rf "$STAGE"
rmdir "$SHARE/.push" 2>/dev/null || true
printf 'Pushed %s to %s; reopen Applications to see it\n' "$NAME" "$DEST"
