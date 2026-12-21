#!/usr/bin/env bash
# Exercise the Linux receiver's delivery functions in a private fixture.
set -euo pipefail

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root"
mkdir -p build
work=$(mktemp -d build/linux-receiver.XXXXXX)
trap 'rm -rf "$work"' EXIT HUP INT TERM

sed -n '/^claim_path() {/,/^}/p; /^shopt -s/p; /^deliver() {/,/^}/p' \
    desktop/linux/taildrop-receiver > "$work/functions.sh"

(
    cd "$work" || exit 1
    source ./functions.sh

    DEST=downloads
    STAGING=queue
    mkdir "$DEST" "$STAGING" "$DEST/folder"
    log() { :; }
    announce() { :; }
    note_stuck() { return 1; }

    printf 'new' > "$STAGING/photo.tar.gz"
    printf 'new' > "$STAGING/.hidden"
    printf 'new' > "$STAGING/folder"
    printf 'old' > "$DEST/photo.tar.gz"
    printf 'partial' > "$STAGING/incomplete.partial"

    delivered=0
    deliver
    [[ $delivered == 3 && $pending == 0 ]] || {
        echo "FAIL: expected 3 deliveries, got $delivered (pending=$pending)" >&2
        exit 1
    }
    [[ $(<"$DEST/photo.tar.gz") == old && $(<"$DEST/photo-1.tar.gz") == new ]] || {
        echo "FAIL: archive suffix collision handling" >&2
        exit 1
    }
    [[ -f "$DEST/.hidden" && -f "$DEST/folder-1" && -f "$STAGING/incomplete.partial" ]] || {
        echo "FAIL: hidden/folder/partial handling" >&2
        exit 1
    }

    # A second pass must not deliver anything twice.
    deliver
    [[ $delivered == 3 ]] || {
        echo "FAIL: second pass delivered files again" >&2
        exit 1
    }
)

echo "PASS linux-receiver"
