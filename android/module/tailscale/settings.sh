#!/system/bin/sh
#
# `set -e` is on, and this file is *sourced* by every script in the module, so
# it applies to the sourcing shell too. That makes any command here that
# fails fatal: the script that sourced us dies before it has printed
# anything, which is the worst possible moment to fail silently. Every
# command below is therefore written to survive its own failure.
set -e

# Files this module writes are root's alone until something proves
# otherwise. Every file created after this line inherits this PERMISSION:
# 077 removes group and other, so a log, a store or a token file lands at
# 0600 and nothing readable-but-rootless can open it. The old install ran
# at the caller's umask, which was 0666/0722 depending on who sourced us,
# which is how a private file readable by every app on the phone happened
# in the first place.
umask 077

# Custom settings

# Set tailscale directory variables
TS_DIR="/data/adb/tailscale"
TS_BIN_DIR="${TS_DIR}/bin"
TS_SCRIPTS_DIR="${TS_SCRIPTS_DIR:-${TS_DIR}/scripts}"

# Magisk and KernelSU move modules_update/<id> to modules/<id> at boot.
TS_MOD_DIR=/data/adb/modules/paras-tailscaled
export TS_MOD_DIR
export TS_MOD_PROP="${TS_MOD_DIR}/module.prop"

# Where "what version is current?" is answered from. This is a release asset
# behind GitHub's /releases/latest/ redirect, not the GitHub API:
# unauthenticated api.github.com allows only 60 requests/hour per IP, and
# phones sit behind CGNAT where a whole carrier can share one address, so an
# API-based check gets 403'd for hours at a time.
# The feed is a file on the default branch, not /releases/latest/download/:
# this repo publishes BOTH module releases and (for historical builds) daemon binaries
# (v1.105.0-android), so "latest" would flip between the two and break the
# check roughly half the time. One pinned URL cannot do that.
export TS_UPDATE_REPO="${TS_UPDATE_REPO:-AISYLE5/TailNova}"
export TS_LATEST_URL="${TS_LATEST_URL:-https://raw.githubusercontent.com/${TS_UPDATE_REPO}/main/tailscale-latest.json}"

# Set path environment for busybox & other.
export PATH="${TS_DIR}/bin:${TS_DIR}/scripts:/data/adb/magisk:/data/adb/ksu/bin:$PATH:/system/bin:${TS_MOD_DIR}/system/bin"
export HOME="/data/adb/tailscale/" # Because tailscaled will write log to $HOME

# tailscaled inherits TMPDIR from whoever started it. Start it once from an app
# and it keeps pointing at that app's cache directory forever — and when that
# app is later uninstalled the path vanishes, incoming Taildrop files fail to
# stage, and every send reports success while nothing is ever written.
# Pin it inside the module so the daemon is independent of its launcher.
export TMPDIR="${TS_DIR}/tmp"
# Not fatal if it fails: a missing TMPDIR is reported by the daemon
# itself, which is a better place for the news than a silent exit here.
[ -d "$TMPDIR" ] || mkdir -p "$TMPDIR" 2>/dev/null || true

# Set tailscaled & tailscale configuration
# A zero port requests automatic binding. Never source user-controlled text.
if [ -z "${TS_PORT:-}" ] && [ -f "$TS_DIR/udp.port" ]; then
	IFS= read -r TS_PORT < "$TS_DIR/udp.port" || true
fi
case "${TS_PORT:-}" in
	0) ;;
	''|0*|*[!0-9]*) TS_PORT=41641 ;;
	*) if [ "${#TS_PORT}" -gt 5 ] || [ "$TS_PORT" -gt 65535 ]; then TS_PORT=41641; fi ;;
esac

# Set tailscaled directory variables
export TS_RUN_DIR="${TS_DIR}/run"

# Set tailscaled log variables
export TS_LOG_FILE="${TS_RUN_DIR}/tailscaled.log"
export TS_RUN_LOG_FILE="${TS_RUN_DIR}/runs.log"

# The tailscale CLI. Defined here rather than only in tailscaled.api so every
# script that sources settings.sh can reach it -- an undefined TS_CLI expands to
# nothing and turns "tailscale" into a no-op that silently succeeds.
export TS_CLI="${TS_BIN_DIR}/tailscale"


export TS_DROP_DIR="${TS_DROP_DIR:-/sdcard/Download/Taildrop}"
GUARD="$TS_BIN_DIR/tb-guard"

ensure_supervisor() {
	"$GUARD" ping && return 0
	[ ! -f "$TS_MOD_DIR/disable" ] || return 1
	mkdir -p "$TS_RUN_DIR" || return 1
	nohup "$GUARD" serve 6>&- 7>&- 8>&- 9>&- </dev/null >>"$TS_RUN_LOG_FILE" 2>&1 &
	for attempt in 1 2 3 4 5 6 7 8 9 10; do
		sleep 0.1
		"$GUARD" ping && return 0
	done
	return 1
}

. "$TS_SCRIPTS_DIR/release.sh"
case "${0##*/}" in tailscaled.api|tailscaled.receive) TS_ZH=0 ;; *) ts_language ;; esac

ts_text() {
	if [ "$TS_ZH" = 1 ]; then printf '%s' "$2"; else printf '%s' "$1"; fi
}

# Both format strings are literals. Dynamic values are separate arguments.
ts_printf() {
	_fmt="$1"
	[ "$TS_ZH" = 0 ] || _fmt="$2"
	shift 2
	# shellcheck disable=SC2059
	printf "$_fmt" "$@"
}

ts_module_desc() {
	case "$1" in
	running)
		if "$GUARD" ping; then
			ts_text '[ ✔ tailscaled running · Taildrop ready ] ' '[ ✔ tailscaled 运行中 · Taildrop 已就绪 ] '
		else
			ts_text '[ ✔ tailscaled running · receiver down ] ' '[ ✔ tailscaled 运行中 · 接收服务已停止 ] '
		fi
		;;
	stopped) ts_text '[ ✘ tailscaled stopped ] ' '[ ✘ tailscaled 已停止 ] ' ;;
	*) return 1 ;;
	esac
}

# ts_module_status <running|stopped>
#
# Writes the state into module.prop, but only when what it says actually
# changes. A missing or unreadable module.prop is not fatal: the module
# still works, it just does not advertise itself in the manager.
ts_module_status() {
	_want="$1"
	_desc="$(ts_module_desc "$_want")" || return 0
	_desc="$_desc$(ts_text 'Runs the Tailscale daemon on a rooted phone, with an app for sending files and a desktop integration.' '在已获取 Root 权限的手机上运行 Tailscale 守护进程，支持通过应用发送文件和桌面集成。')"

	_have=""
	if [ -f "$TS_MOD_PROP" ]; then
		_have="$(sed -n 's/^description=//p' "$TS_MOD_PROP" 2>/dev/null | head -1)"
	fi
	[ "$_have" = "$_desc" ] && return 0

	mkdir -p "$TS_RUN_DIR" 2>/dev/null

	[ -f "$TS_MOD_PROP" ] || return 0
	# The status and module summary change together on a locale switch.
	_tmp="$TS_MOD_PROP.ts.$$"
	if sed "s@^description=.*@description=${_desc}@" \
		"$TS_MOD_PROP" > "$_tmp" 2>/dev/null; then
		mv -f "$_tmp" "$TS_MOD_PROP" 2>/dev/null || rm -f "$_tmp" 2>/dev/null
	else
		rm -f "$_tmp" 2>/dev/null
	fi
	return 0
}

current_version() { "$TS_BIN_DIR/tailscaled" --version 2>/dev/null | head -1 | tr -d ' \r'; }

ts_probe() {
	"$GUARD" health </dev/null || echo localapi
}

# Read and validate a single release document per operation.
fetch_feed() {
	local raw fields
	FEED_ERROR=feed-unreachable
	raw="$(ts_fetch "$TS_LATEST_URL" 20 2>/dev/null)" || return 1
	FEED_ERROR=feed-invalid
	fields="$(printf '%s' "$raw" | "$TS_BIN_DIR/jq" -ers --arg repo "$TS_UPDATE_REPO" '
		if length != 1 then empty else .[0] end |
		select((.repo | ascii_downcase) == ($repo | ascii_downcase)) |
		if .status == "unpublished" then "unpublished"
		else
			select(.version | test("^[0-9]+(\\.[0-9]+){2,3}\\z")) |
			select(.tag == ("v"+.version+"-android") and .assets.arm64 == ("tailscale_"+.version+"_arm64.tgz")) |
			select(.publishedAtEpoch | type == "number" and . > 0 and . < 100000000000 and floor == .) |
			"\(.version) \(.publishedAtEpoch)"
		end' 2>/dev/null)" || return 1
	if [ "$fields" = unpublished ]; then FEED_ERROR=unpublished; return 1; fi
	FEED_VERSION="${fields% *}"
	FEED_EPOCH="${fields#* }"
	FEED_ERROR=""
	[ -n "${TS_RUN_DIR:-}" ] || return 0
	printf '%s\n' "$FEED_VERSION" > "$TS_RUN_DIR/latest.version.$$" &&
		mv -f "$TS_RUN_DIR/latest.version.$$" "$TS_RUN_DIR/latest.version" || true
}

# ---------------------------------------------------------------------------
# Auto-update settings
# ---------------------------------------------------------------------------
# The tailscaled binary is static and never updates itself, so without this it
# drifts behind upstream and Tailscale's own health check nags about it.
# Read data only. Never evaluate a configuration line as shell code.
ts_runtime() {
	local key value
	[ -f "$TS_DIR/runtime.conf" ] || return 0
	while IFS='=' read -r key value || [ -n "$key" ]; do
		case "$key=$value" in
			TS_UPDATE_AUTO=true|TS_UPDATE_AUTO=false) TS_UPDATE_AUTO="$value"; continue ;;
		esac
		case "$value" in ''|0*|*[!0-9]*|????*) continue ;; esac
		case "$key" in
			TS_HEALTH_CYCLES) if [ "$value" -le 4 ]; then TS_HEALTH_CYCLES="$value"; fi ;;
			TS_UPDATE_INTERVAL_HOURS) if [ "$value" -le 168 ]; then TS_UPDATE_INTERVAL_HOURS="$value"; fi ;;
		esac
	done < "$TS_DIR/runtime.conf"
	return 0
}
ts_runtime
export TS_HEALTH_CYCLES="${TS_HEALTH_CYCLES:-3}"
export TS_UPDATE_AUTO="${TS_UPDATE_AUTO:-true}"
export TS_UPDATE_INTERVAL_HOURS="${TS_UPDATE_INTERVAL_HOURS:-24}"

# A freshly published build is held back for this long before phones are offered
# it. The check interval is not the risk; the timing is. Without a window, a bad
# upstream release reaches every phone within minutes of our CI finishing, which
# is too fast to notice and withdraw. Rollback still protects each device, but
# it is better not to roll the whole fleet back in the first place.
export TS_UPDATE_SETTLE_HOURS="${TS_UPDATE_SETTLE_HOURS:-6}"

# Coloring
normal="\033[0m"
orange="\033[1;38;5;208m"
red="\033[1;31m"
green="\033[1;32m"
yellow="\033[1;33m"
blue="\033[1;34m"

# Logs function
log() {
  # Selects the text color according to the parameters
  case $1 in
  Info) color="${blue}" ;;
  Success) color="${green}" ;;
  Error) color="${red}" ;;
  Warning) color="${yellow}" ;;
  Debug) color="${orange}" ;;
  *) color="${normal}" ;;
  esac
  local CURRENT_TIME message
  CURRENT_TIME=$(date +"%H:%M:%S" 2>/dev/null || echo "--:--:--")
  message="${CURRENT_TIME} [$1]: $2"
  if [ -t 1 ]; then
    # Prints messages to the console
    if [ "$TS_ZH" = 1 ] && [ -n "${3:-}" ]; then
      echo "${color}${CURRENT_TIME} [$1]: $3${normal}" || true
    else
      echo "${color}${message}${normal}" || true
    fi
  fi
  printf '%s\n' "$message" >>"$TS_RUN_LOG_FILE" 2>/dev/null || true
}

[ -n "${DEBUG:-}" ] && set -u && set -x && PS4='+ ${0##*/}:${LINENO}: ' || true
