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
eval "$(sed -n '/^ts_health() {/,/^}/p; /^latest_version() {/,/^}/p; /^fetch_feed() {/,/^}/p; /^feed_field() {/,/^}/p' settings.sh)"
eval "$(sed -n '/^api_status() {/,/^}/p; /^api_update_check() {/,/^}/p' scripts/tailscaled.api)"
need_cli() { :; }
module_version() { echo fixture; }
ensure_supervisor() { :; }
running=true
busybox() { [ "$1 $2 $3" = "pgrep -x tailscaled" ] && [ "$running" = true ]; }
current_version() { echo 1.106.6; }
getprop() { echo 5555; }
timeout() { echo '{"RouteAll":true,"ShieldsUp":false,"RunSSH":true,"RunWebClient":false}'; }
ts_json() {
	echo '{"Self":{"DNSName":"phone.example."},"Peer":{
		"a":{"Online":true,"Active":true,"CurAddr":"direct","Relay":"home"},
		"b":{"Online":true,"Active":true,"PeerRelay":"device","Relay":"home"},
		"c":{"Online":true,"Active":true,"Relay":"home"},
		"d":{"Online":true,"Active":false,"Relay":"home"},
		"e":{"Online":false,"Active":true,"CurAddr":"stale"},
		"f":{"Online":true,"Active":true}}}'
}
api_status | "$JQ" -e '
	.self.host == "phone" and .adbPort == "5555" and
	.prefs == {"accept-routes":true,"shields-up":false,"run-ssh":true,"run-webclient":false} and
	[.peers[].link]==["direct","peer","derp","idle","offline","unknown"] and
	[.peers[].direct]==[true,false,false,false,false,false] and
	[.peers[].relay]==["","device","home","","",""]' >/dev/null
running=false
api_status | "$JQ" -e '
	.daemon=="stopped" and .backend=="Stopped" and .health=="stopped" and
	.peers==[] and (.prefs | all(. == false))' >/dev/null
echo "Peer paths, preferences and stopped daemon: PASS"
test "$(ts_health '{}')" = localapi
test "$(ts_health '{"BackendState":"NeedsLogin"}')" = inactive
test "$(ts_health '{"BackendState":"Running","Self":{"Online":false}}')" = offline
both='{"BackendState":"Running","Self":{"Online":true,"TailscaleIPs":["100.64.0.1","fd7a::1"]},"Peer":{"p":{"Online":true,"TailscaleIPs":["100.64.0.2","fd7a::2"]}}}'
ip() {
	case "$1 $2" in
		"link show") [ "$fault" = tun ] || echo '<UP,LOWER_UP>' ;;
		"-4 rule") [ "$fault" = route4 ] || echo 'lookup 52' ;;
		"-6 rule") echo 'lookup 52' ;;
		"-4 route") echo 'dev tailscale0' ;;
		"-6 route") [ "$fault" = route6 ] || echo 'dev tailscale0' ;;
	esac
}
for fault in tun route4 route6 ok; do test "$(ts_health "$both")" = "$fault"; done
echo "LocalAPI, TUN and dual-stack routing: PASS"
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
