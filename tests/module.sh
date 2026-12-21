#!/bin/sh
# Exercise production functions with private fixtures. No device, network or service actions.
set -eu
scripts="$PWD/android/module/tailscale/scripts"
mkdir -p build
jq_bin="$(command -v jq || true)"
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
version_is_newer 1.10.0 1.9.99
version_is_newer 1.10.0.1 1.10.0
for ver in 1.10.0 1.10.0-dev123 1.10.0.0 1.11.1 invalid ""; do
	if version_is_newer 1.10.0 "$ver"; then exit 1; fi
done
echo "Mandatory release checks and version ordering: PASS"

mkdir inbox drop dest run module
TS_DIR=.
TS_RUN_DIR=run
TS_MOD_DIR=module
TS_CLI=mock
INBOX=inbox
DROP_DIR=drop
DEST=dest
timeout() { :; }
log_line() { :; }
busybox() { "$@"; }
rm() { test "$2" = inbox/same.txt && mv "$2" duplicate; }
am() { printf '%s\n' "$*" >> run/notify.log; }
notify_start='start -f 0x10000000 -n com.paras.tailbridge/.ReceiveNotifier -a com.paras.tailbridge.RECEIVED'
sed -n '/^notify() {/,/^}/p; /^copy_out() {/,/^}/p; /^note_stuck() {/,/^}/p; /^drain() {/,/^}/p' "$scripts/tailscaled.receive" |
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
test "$(grep -Fxc "$notify_start" run/notify.log)" -eq 1
DEST=./drop
printf item > drop/item
drain
test "$(cat dest/item)" = item
test "$(grep -Fxc "$notify_start" run/notify.log)" -eq 2
if drain; then exit 1; fi
(
    mkdir custom
    printf './custom\n' > taildrop.dir
    sed 's|/storage/|./|g' drain.sh > custom-drain.sh
    . ./custom-drain.sh
    printf fresh > drop/changed
    drain event
    test "$(cat custom/changed)" = fresh
)
echo "File collision, aliased folder and destination changes: PASS"

(
	_STUCK_FILE=run/stuck.list
	log_line() { printf '%s\n' "$1" >> run/export.log; }
	printf unchanged > run/previous
	printf data > drop/retry.txt
	DEST=run/previous
	if drain event; then exit 1; fi
	if drain event; then exit 1; fi
	test -f drop/retry.txt
	test "$(cat run/previous)" = unchanged
	test "$(grep -c 'could not export retry.txt' run/export.log)" -eq 1
	DEST=dest
	drain event
	test -f dest/retry.txt
)
echo "Silent export failure and retry: PASS"

sed -n '/^wanted() {/,/^}/p; /^cmd_run() {/,/^}/p' "$scripts/tailscaled.update" > update.sh
. ./update.sh
current_version() { echo attempted >> attempts; echo 1; }
fetch_feed() { return 1; }
write_state() { echo "$1" > state; }
touch_stamp() { echo checked > stamp; }
log() { :; }
TS_UPDATE_AUTO=true
TS_BIN_DIR=./bin
due() { return 0; }
echo stopped > run/daemon.wanted
cmd_run --scheduled
test ! -e attempts
echo running > run/daemon.wanted
if cmd_run --scheduled; then exit 1; fi
test "$(cat state)" = feed-unreachable
fetch_feed() { FEED_ERROR=unpublished; return 1; }
sleep() { exit 1; }
if cmd_run --scheduled; then exit 1; fi
test "$(cat state)" = unpublished
test "$(cat stamp)" = checked
touch module/disable
cmd_run --scheduled
test "$(wc -l < attempts)" -eq 2
echo "Scheduled update policy: PASS"

sed -n '/^ts_runtime() {/,/^}/p' "$scripts/../settings.sh" > config.sh
. ./config.sh
TS_DIR=.
printf '%s\n' 'TS_UPDATE_AUTO=false' \
	'TS_HEALTH_CYCLES=3' 'TS_HEALTH_CYCLES=08' 'TS_UPDATE_INTERVAL_HOURS=168' \
	'TS_UPDATE_INTERVAL_HOURS=169' 'TS_DIR=other' 'TS_UPDATE_AUTO=$(touch unsafe)' > runtime.conf
ts_runtime
test "$TS_UPDATE_AUTO/$TS_HEALTH_CYCLES/$TS_UPDATE_INTERVAL_HOURS/$TS_DIR" = false/3/168/.
test ! -e unsafe
timeout() { echo pull >> pulls; }
printf data > drop/event
drain event
test ! -e pulls && test -f dest/event
drain pull || :
test "$(cat pulls)" = pull
echo "Runtime configuration and delivery: PASS"

if [ -n "$jq_bin" ]; then
    sed -n '/^fetch_feed() {/,/^}/p' "$scripts/../settings.sh" > feed.sh
    sed -n '/^status_tailscaled() {/,/^}/p' "$scripts/tailscaled.service" >> feed.sh
    . ./feed.sh
    TS_BIN_DIR="$(dirname "$jq_bin")"
    TS_UPDATE_REPO=example/project
    TS_LATEST_URL=fixture
    ts_fetch() { printf '%s' "$doc"; }
    doc='{"repo":"example/project","version":"1.2.3","tag":"v1.2.3-android","publishedAtEpoch":1234,"assets":{"arm64":"tailscale_1.2.3_arm64.tgz"}}'
    fetch_feed
    test "$FEED_VERSION/$FEED_EPOCH" = 1.2.3/1234
    doc="$doc$doc"
    if fetch_feed; then exit 1; fi
    test "$FEED_ERROR" = feed-invalid
    doc='{"repo":"example/project","status":"unpublished"}'
    if fetch_feed; then exit 1; fi
    test "$FEED_ERROR" = unpublished
    TS_CLI=mock
    TS_ZH=0
    _tailscaled() { :; }
    ip() { echo '2: wlan0 inet 192.168.1.5/24 scope global'; }
    timeout() { printf '%s' "$doc"; }
    doc='{"BackendState":"Running","Self":{"HostName":"local","Addrs":["192.168.1.5:123","[::1]:80"]},"Peer":{"a":{"ID":"1","HostName":"remote","Online":true,"ExitNodeOption":true,"TxBytes":1024}},"ExitNodeStatus":{"ID":"1","Online":true}}'
    status_tailscaled all > report
    grep -q 'wlan0  private' report
    grep -q 'remote  connected' report
    grep -q '1 KiB' report
    grep -q 'Exit nodes  1 online / 0 offline' report
    doc='{"BackendState":"Stopped"}'
    if status_tailscaled summary > stopped; then exit 1; fi
    echo "Release validation and CLI status: PASS"
fi
