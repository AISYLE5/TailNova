#!/bin/sh
# Run from the repository root with sh tests/clipboard/receive.sh.
# No su, clipboard, daemon or network. All fixture files stay under build/.
set -eu
work=$(mktemp -d build/clip-test.XXXXXX)
sed -n '/^receive_clip() {/,/^}/p' tailscale/scripts/tailscaled.receive > "$work/dispatch.sh"
cd "$work"
. ./dispatch.sh
TS_RUN_DIR=.
busybox() { "$@"; }
timeout() { printf 'Broadcast completed: result=%s\n' "$ack"; }
rm() { test "$1" = -f && mv "$2" "consumed-$ack"; }
base=TBCLIP2-1234567890abcdef1234567890abcdef.tbclip
printf 'ordinary file' > "$base"
if receive_clip "$base" 13; then exit 1; fi
printf 'TBCLIP2|fixture' > "$base"
if receive_clip "$base" 350001; then exit 1; fi
ack=73
if receive_clip "$base" 15; then exit 1; fi
test -s "$base"
ack=0
receive_clip "$base" 15
test -s "$base"
for ack in 71 72; do
    printf 'TBCLIP2|fixture' > "$base"
    receive_clip "$base" 15
    test -s "consumed-$ack"
    test ! -s clip2.pending
done
echo "Taildrop dispatch: PASS"
