#!/system/bin/sh
# On-device fixture checks, run with sh after installing the matching scripts.
# No live service or route changes. All input and output stay in memory.
set -e
cd /data/adb/tailscale
. ./settings.sh
JQ="$TS_BIN_DIR/jq"
eval "$(sed -n '/^api_status() {/,/^}/p; /^api_update_check() {/,/^}/p; /^version_is_newer() {/,/^}/p' scripts/tailscaled.api)"
need_cli() { :; }
module_version() { echo fixture; }
ensure_supervisor() { :; }
supervisor_running() { return 0; }
timeout() { echo '{}'; }
ts_json() {
	echo '{"Peer":{
		"a":{"Online":true,"Active":true,"CurAddr":"direct","Relay":"home"},
		"b":{"Online":true,"Active":true,"PeerRelay":"device","Relay":"home"},
		"c":{"Online":true,"Active":true,"Relay":"home"},
		"d":{"Online":true,"Active":false,"Relay":"home"},
		"e":{"Online":false,"Active":true,"CurAddr":"stale"},
		"f":{"Online":true,"Active":true}}}'
}
api_status | "$JQ" -e '
	[.peers[].link]==["direct","peer","derp","idle","offline","unknown"] and
	[.peers[].direct]==[true,false,false,false,false,false] and
	[.peers[].relay]==["","device","home","","",""]' >/dev/null
echo "Peer paths: PASS"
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
current_version() { echo 1.106.6; }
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
