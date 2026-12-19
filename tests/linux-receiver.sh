#!/usr/bin/env bash
# Exercise the actual delivery functions without starting a receiver.
set -euo pipefail
mkdir -p build
work=$(mktemp -d build/linux-receiver.XXXXXX)
sed -n '/^claim_path() {/,/^}/p; /^shopt -s/p; /^deliver() {/,/^}/p' desktop/linux/taildrop-receiver > "$work/functions.sh"
cd "$work"
source ./functions.sh
DEST=downloads
STAGING=queue
mkdir "$DEST" "$STAGING" "$DEST/folder"
log() { :; }
announce() { :; }
note_stuck() { return 1; }
delivered=0
for name in photo.tar.gz .hidden folder; do
    printf 'new' > "$STAGING/$name"
done
printf 'old' > "$DEST/photo.tar.gz"
printf 'part' > "$STAGING/incomplete.partial"
deliver
[[ $delivered == 3 && $pending == 0 ]]
[[ $(<downloads/photo.tar.gz) == old && $(<downloads/photo-1.tar.gz) == new ]]
[[ -f downloads/.hidden && -f downloads/folder-1 && -f queue/incomplete.partial ]]
deliver
[[ $delivered == 3 ]]
echo "Linux collision and staging checks: PASS"
