#!/bin/sh
# Exercise production functions with private fixtures. No device, network or service actions.
set -eu
scripts="$PWD/android/module/tailscale/scripts"
mkdir -p build
work=$(mktemp -d build/module-test.XXXXXX)
cd "$work"
. "$scripts/release.sh"
(
	printf sample > source
	sum=$(sha256sum < source | cut -d' ' -f1)
	ts_fetch() {
		case "$1" in
			*/SHA256SUMS) printf '%s\n' "$manifest" ;;
			*/asset) cat source ;;
			*) return 1 ;;
		esac
	}
	manifest="$sum  asset"
	verified_asset https://fixture asset output
	cmp source output
	for manifest in "" "$sum  different" "bad  asset" "$sum  asset
$sum  asset"; do
		if verified_asset https://fixture asset output; then exit 1; fi
	done
	manifest="$sum  asset"
	printf changed > source
	if verified_asset https://fixture asset output; then exit 1; fi
	sha256sum() { return 1; }
	if verified_asset https://fixture asset output; then exit 1; fi
)
echo "Mandatory release checks: PASS"

mkdir inbox drop dest run module
TS_RUN_DIR=run
TS_MOD_DIR=module
TS_CLI=mock
INBOX=inbox
DROP_DIR=drop
DEST=dest
timeout() { :; }
notify() { :; }
log_line() { :; }
busybox() { "$@"; }
rm() { test "$2" = inbox/same.txt && mv "$2" duplicate; }
sed -n '/^copy_out() {/,/^}/p; /^drain() {/,/^}/p' "$scripts/tailscaled.receive" |
	sed 's|DEST=/sdcard/Download/Tailscale|DEST=dest|' > drain.sh
. ./drain.sh
printf AAAA > drop/report.txt
printf BBBB > inbox/report.txt
printf CCCC > drop/same.txt
cp drop/same.txt inbox/same.txt
drain
test "$(cat dest/report.txt)" = AAAA
test "$(cat dest/report-1.txt)" = BBBB
test "$(cat duplicate)" = CCCC
test "$count" = 3
DEST=./drop
printf item > drop/item
drain
test "$(cat dest/item)" = item
if drain; then exit 1; fi
echo "File collision and aliased folder: PASS"

sed -n '/^wanted() {/,/^}/p; /^cmd_run() {/,/^}/p' "$scripts/tailscaled.update" > update.sh
. ./update.sh
current_version() { echo attempted >> attempts; echo 1; }
fetch_feed() { return 1; }
write_state() { echo "$1" > state; }
log() { :; }
TS_UPDATE_ATTEMPTS=1
TS_UPDATE_AUTO=true
echo stopped > run/daemon.wanted
cmd_run --scheduled
test ! -e attempts
echo running > run/daemon.wanted
if cmd_run --scheduled; then exit 1; fi
test "$(cat state)" = feed-unreachable
fetch_feed() { FEED_ERROR=unpublished; return 1; }
TS_UPDATE_ATTEMPTS=30
sleep() { exit 1; }
if cmd_run --scheduled; then exit 1; fi
test "$(cat state)" = unpublished
touch module/disable
cmd_run --scheduled
test "$(wc -l < attempts)" -eq 2
echo "Scheduled update policy: PASS"

# Replay only the live-daemon health branch with a mock service.
sed -n '/^[[:space:]]*\[ "\$_cooldown" -le 0 \]/,/^[[:space:]]*# Repair lost/p' \
	"$scripts/keepalive.sh" | sed '$d' | sed '$d' | sed '$d' > monitor.sh
test -s monitor.sh
TS_SCRIPTS_DIR=.
TS_RUN_LOG_FILE=run/log
printf '#!/bin/sh\necho "$1" >> recovery\n' > tailscaled.service
chmod +x tailscaled.service
busybox() { test "$1" = flock; }
log_keepalive() { :; }
ts_probe() { echo "$state"; }
_want_daemon=1
_failures=0
_cooldown=0
for state in localapi localapi ok offline inactive route4 route6; do
	. ./monitor.sh
done
test ! -e recovery
state=tun
. ./monitor.sh
test "$(cat recovery)" = refresh
for state in localapi localapi localapi localapi; do
	. ./monitor.sh
done
test "$(wc -l < recovery)" -eq 1
echo "Health thresholds and cooldown: PASS"
