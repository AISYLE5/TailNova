#!/system/bin/sh
# Simulate the local API, preferences, routes and update feed. No device required.
set -e
if [ -d android/module/tailscale ]; then
	cd android/module/tailscale
	TS_BIN_DIR=$(dirname "$(command -v jq)")
else
	cd /data/adb/tailscale
	TS_BIN_DIR=$PWD/bin
fi
JQ="$TS_BIN_DIR/jq"
TS_UPDATE_REPO=AISYLE5/tailscaled-reborn
TS_PORT=41641
. ./scripts/release.sh
eval "$(sed -n '/^latest_version() {/,/^}/p; /^fetch_feed() {/,/^}/p; /^feed_field() {/,/^}/p' settings.sh)"
eval "$(sed -n '/^api_status() {/,/^}/p; /^api_update_check() {/,/^}/p' scripts/tailscaled.api)"
module_version() { echo fixture; }
ensure_supervisor() { :; }
GUARD=false
current_version() { echo 1.106.6; }
getprop() { echo 5555; }
api_status | "$JQ" -e '
	.daemon=="stopped" and .backend=="Stopped" and .health=="stopped" and
	.peers==[] and (.prefs | all(. == false))' >/dev/null
echo "Stopped dashboard: PASS"
ts_fetch() { [ -n "$fixture" ] && echo "$fixture"; }
err() { echo "$1"; exit 0; }
fixture=''
test "$(api_update_check)" = feed-unreachable
fixture='{"repo":"AISYLE5/tailscaled-reborn","status":"unpublished"}'
test "$(api_update_check)" = unpublished
fixture='{"repo":"AISYLE5/tailscaled-reborn","version":"1.107.0"}'
test "$(api_update_check)" = feed-invalid
for ver in 1.106.6 1.107.0; do
	fixture="{\"repo\":\"AISYLE5/tailscaled-reborn\",\"version\":\"$ver\",\"tag\":\"v$ver-android\",\"assets\":{\"arm64\":\"tailscale_${ver}_arm64.tgz\"}}"
	api_update_check | "$JQ" -e '.available == (.latest != .current)' >/dev/null
done
echo "Feed states: PASS"
