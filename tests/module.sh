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
grep -Fx 'start -f 0x10000000 -n com.paras.tailbridge/.ReceiveNotifier -a com.paras.tailbridge.RECEIVED --ei count 3 --es names report.txt, same.txt, report-1.txt' run/notify.log >/dev/null
DEST=./drop
printf item > drop/item
drain
test "$(cat dest/item)" = item
grep -Fx 'start -f 0x10000000 -n com.paras.tailbridge/.ReceiveNotifier -a com.paras.tailbridge.RECEIVED --ei count 1 --es names item' run/notify.log >/dev/null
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
log() { :; }
TS_UPDATE_ATTEMPTS=1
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
TS_UPDATE_ATTEMPTS=30
sleep() { exit 1; }
if cmd_run --scheduled; then exit 1; fi
test "$(cat state)" = unpublished
touch module/disable
cmd_run --scheduled
test "$(wc -l < attempts)" -eq 2
echo "Scheduled update policy: PASS"

# Replay only the live-daemon health branch with a mock service.
sed -n '/^monitor_health() {/,/^}/p' "$scripts/keepalive.sh" > monitor.sh
. ./monitor.sh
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
_next_probe=0
TS_HEALTH_CYCLES=1
ts_module_status() { :; }
for state in localapi localapi ok offline inactive route4 route6; do
	monitor_health
done
test ! -e recovery
state=tun
monitor_health
test "$(cat recovery)" = refresh
for state in localapi localapi localapi localapi; do
	monitor_health
done
test "$(wc -l < recovery)" -eq 1
_cooldown=0
TS_HEALTH_CYCLES=3
ts_probe() { echo probe >> probes; echo "$state"; }
for state in ok ok ok localapi localapi ok; do monitor_health; done
test "$(wc -l < probes)" -eq 4
echo "Health intervals, thresholds and cooldown: PASS"

sed -n '/^ts_runtime() {/,/^}/p' "$scripts/../settings.sh" > config.sh
. ./config.sh
TS_DIR=.
printf '%s\n' 'TS_UPDATE_AUTO=false' 'TS_RECEIVE_INTERVAL=20' 'TS_RECEIVE_INTERVAL=0' \
	'TS_HEALTH_CYCLES=3' 'TS_HEALTH_CYCLES=08' 'TS_UPDATE_INTERVAL_HOURS=168' \
	'TS_UPDATE_INTERVAL_HOURS=169' 'TS_DIR=other' 'TS_UPDATE_AUTO=$(touch unsafe)' > runtime.conf
ts_runtime
test "$TS_UPDATE_AUTO/$TS_RECEIVE_INTERVAL/$TS_HEALTH_CYCLES/$TS_UPDATE_INTERVAL_HOURS/$TS_DIR" = false/20/3/168/.
test ! -e unsafe
timeout() { echo pull >> pulls; }
printf data > drop/event
drain event
test ! -e pulls && test -f dest/event
drain pull || :
test "$(cat pulls)" = pull
sed -n '/^private_pending() {/,/^}/p' "$scripts/tailscaled.receive" > pending.sh
. ./pending.sh
mkdir -p files/user
touch files/user/transfer.partial files/user/old.deleted
if private_pending; then exit 1; fi
mv files/user/transfer.partial files/user/ready
private_pending
echo "Runtime configuration, private queue and event sweep: PASS"

sed -n '/^queue_delivery() {/,/^}/p' "$scripts/tailscaled.receive" > delivery.sh
. ./delivery.sh
(
	TS_MOD_DIR=enabled
	mkdir enabled
	echo running > run/daemon.wanted
	pending=
	queue_delivery
	test "$pending" = pull
	mv files/user/ready exported
	touch files/user/.hidden
	private_pending
	mv files/user/.hidden exported-hidden
	touch drop/loading.partial
	pending=
	queue_delivery
	test -z "$pending"
	mv drop/loading.partial drop/ready
	queue_delivery
	test "$pending" = event
	echo stopped > run/daemon.wanted
	queue_delivery
	test -z "$pending"
	echo running > run/daemon.wanted
	touch enabled/disable
	pending=pull
	queue_delivery
	test -z "$pending"
)
echo "Idle, direct, private, stopped and disabled delivery scheduling: PASS"

# Simulate TUN replacement and stale PIDs without signalling any real process.
sed -n '/^ts_clip_sync() {/,/^}/p' "$scripts/../settings.sh" |
	sed 's|/sys/class/net/tailscale0/|device/|g; s|/proc/|proc/|g' > clip-sync.sh
. ./clip-sync.sh
mkdir -p device proc/42
printf '9\n' > device/ifindex
printf '42 100.64.0.2 9\n' > run/clipboard.pid
printf 'tailbridge-clip\n' > proc/42/comm
printf 'tailbridge-clip\0' > proc/42/cmdline
TS_SCRIPTS_DIR=scripts
kill() { printf '%s\n' "$1" >> signals; }
nohup() { printf '%s\n' "$*" >> launches; }
network="tailscale0 inet 100.64.0.2/32"
ts_clip_sync "$network"
wait
test ! -e launches && test ! -e signals
printf '10\n' > device/ifindex
ts_clip_sync "$network"
wait
test "$(cat signals)" = 42 && test "$(cat launches)" = 'scripts/tailscaled.clipboard serve'
ts_clip_sync ""
test "$(wc -l < signals)" -eq 2
printf 'other\0' > proc/42/cmdline
ts_clip_sync ""
test "$(wc -l < signals)" -eq 2
echo "Clipboard listener lifecycle and PID ownership: PASS"

sed -n '/^stop_legacy_clip() {/,/^}/p' "$scripts/../../customize.sh" |
	sed 's|/proc/|proc/|g' > legacy-clip.sh
. ./legacy-clip.sh
TS_DIR=.
kill() { printf '%s %s\n' "$1" "$2" >> legacy-signals; }
printf 'main\n' > proc/42/comm
printf 'tailbridge-clip\0\0' > proc/42/cmdline
printf '00000 /other/bridge.dex\n' > proc/42/maps
stop_legacy_clip
test ! -e legacy-signals
printf '00000 ./clipboard/bridge.dex\n' > proc/42/maps
stop_legacy_clip
test "$(cat legacy-signals)" = '-TERM 42'
printf 'other\0' > proc/42/cmdline
stop_legacy_clip
test "$(wc -l < legacy-signals)" -eq 1
echo "Legacy clipboard upgrade ownership: PASS"
