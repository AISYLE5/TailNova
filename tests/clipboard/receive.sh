#!/bin/sh
# Run from the repository root with sh tests/clipboard/receive.sh.
# No su, clipboard, daemon or network. All fixture files stay under build/.
set -eu
mkdir -p build
work=$(mktemp -d build/clip-test.XXXXXX)
sed -n '/^receive_clip() {/,/^}/p' android/module/tailscale/scripts/tailscaled.receive > "$work/dispatch.sh"
cd "$work"
. ./dispatch.sh
TS_RUN_DIR=.
DIR=.
DROP_DIR=.
_dir=.
INBOX=inbox
mkdir "$INBOX"
busybox() { "$@"; }
timeout() {
    test "$2" = ./tailscaled.clipboard
    test "$3" = receive
    test "$(cat)" = "$version|fixture"
    printf '%s\n' "$ack"
}
rm() {
    test "$1" = -f
    case "$2" in
        inbox/*) mv "$2" duplicate ;;
        *) mv "$2" "consumed-$version-$ack" ;;
    esac
}
version=TBCLIP2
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
    if [ "$ack" = 71 ]; then cp "$base" "$INBOX/$base"; else printf 'TBCLIP2|another' > "$INBOX/$base"; fi
    receive_clip "$base" 15
    if [ "$ack" = 71 ]; then test -s duplicate; else test -s "$INBOX/$base"; fi
    test -s "consumed-$version-$ack"
    test ! -s clip2.pending
done
version=TBCLIP3
base=TBCLIP3-1234567890abcdef1234567890abcdef.tbclip
printf 'TBCLIP2|fixture' > "$base"
if receive_clip "$base" 15; then exit 1; fi
printf 'TBCLIP3|fixture' > "$base"
ack=71
receive_clip "$base" 15
test ! -s "$base"
version=receipt
printf 'TBCLIP3|receipt' > "$base"
sha256sum "$base" | cut -d' ' -f1 > clip.receipts
timeout() { exit 1; }
receive_clip "$base" 15
test ! -s "$base"
echo "Taildrop dispatch: PASS"
