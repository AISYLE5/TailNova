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

# Set Magisk Tailscale module variables
# The module directory is named after `id` in module.prop, so it cannot be
# hardcoded: the id has changed over the life of this project, and a build
# installed under a different id then could not find its own module.prop.
#
# The installer writes the path down, but it has to write the path the module
# will LIVE at, not the one it is unpacked into: the manager unpacks a module
# into modules_update/ and only moves it to modules/ once the install is
# finished. Recording the temporary path meant that every later read of
# module.prop looked at a directory that no longer existed -- and because
# those reads happen under `set -e`, a failing read took the whole boot
# script down with it. The daemon, the receiver and the supervisor all
# failed to start, silently, on a phone that had been working the day before.
#
# So: trust the recorded path only if module.prop is actually there, and
# otherwise go looking for the module.
TS_MOD_DIR=""
if [ -f "${TS_DIR}/module-dir" ]; then
	TS_MOD_DIR="$(cat "${TS_DIR}/module-dir" 2>/dev/null)"
fi
if [ -n "$TS_MOD_DIR" ] && [ ! -f "${TS_MOD_DIR}/module.prop" ]; then
	TS_MOD_DIR=""
fi
if [ -z "$TS_MOD_DIR" ]; then
	# Find it by the one thing every copy of this module has: the update
	# feed in its module.prop.
	for _prop in /data/adb/modules/*/module.prop; do
		[ -f "$_prop" ] || continue
		grep -q 'tailscaled-reborn' "$_prop" 2>/dev/null || continue
		TS_MOD_DIR="${_prop%/module.prop}"
		break
	done
fi
[ -n "$TS_MOD_DIR" ] || TS_MOD_DIR="/data/adb/modules/paras-tailscaled"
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
export TS_UPDATE_REPO="${TS_UPDATE_REPO:-AISYLE5/tailscaled-reborn}"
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
mkdir -p "$TMPDIR" 2>/dev/null || true

# Set tailscaled & tailscale configuration
# A zero port requests automatic binding. Never source user-controlled text.
if [ -z "${TS_PORT:-}" ] && [ -f "$TS_DIR/udp.port" ]; then
	TS_PORT="$(head -n 1 "$TS_DIR/udp.port" 2>/dev/null || true)"
fi
case "${TS_PORT:-}" in
	0) ;;
	''|0*|*[!0-9]*) TS_PORT=41641 ;;
	*) if [ "${#TS_PORT}" -gt 5 ] || [ "$TS_PORT" -gt 65535 ]; then TS_PORT=41641; fi ;;
esac
export TS_DAEMON_CMD="tailscaled -no-logs-no-support -port $TS_PORT"

# Set tailscaled directory variables
export TS_RUN_DIR="${TS_DIR}/run"

# Set tailscaled log variables
export TS_LOG_FILE="${TS_RUN_DIR}/tailscaled.log"
export TS_RUN_LOG_FILE="${TS_RUN_DIR}/runs.log"

# The tailscale CLI. Defined here rather than only in tailscaled.api so every
# script that sources settings.sh can reach it -- an undefined TS_CLI expands to
# nothing and turns "tailscale" into a no-op that silently succeeds.
export TS_CLI="${TS_BIN_DIR}/tailscale"

# Where Taildrop deliveries are placed so they show up in the Files app.
export TS_TAILDROP_DIR="${TS_TAILDROP_DIR:-/sdcard/Download/Tailscale}"

# The app can move the receive folder. It writes the chosen absolute path to
# taildrop.dir when the user picks one, and removes the file to go back to the
# default. Read here, at source time, because the receiver learns its
# destination once when it starts. Only an absolute path is trusted: a blank
# or mangled line must not turn the destination into "/".
if [ -f "${TS_DIR}/taildrop.dir" ]; then
	_ts_chosen="$(head -n 1 "${TS_DIR}/taildrop.dir" 2>/dev/null || true)"
	case "${_ts_chosen}" in
	/*) TS_TAILDROP_DIR="${_ts_chosen}" ;;
	esac
	unset _ts_chosen
fi
export TS_TAILDROP_DIR

# Module status in the root manager
# ---------------------------------------------------------------------------
#
# The root manager shows a module's description line in its list, and this
# module puts the daemon's state there. That is worth doing -- it is the
# first place a person looks to see whether the daemon is alive -- but it
# used to be written only when the daemon was started or stopped.
#
# A daemon that was killed rather than stopped never produced a "stopped"
# message, so the root manager went on saying "running" for hours, on a
# phone that had no Tailscale at all. The line was not wrong when it was
# written; it was simply never revised.
#
# So the state is now re-checked rather than remembered. The description is
# rewritten only when what it says actually changes, because module.prop
# lives on flash and rewriting it every few seconds is wear for nothing.
#
# The clock used to be part of this line, but it was stamped once when the
# supervisor started and then froze, so "7:28" stayed on screen all day.
# The line now says what is true right now instead: whether the daemon is
# up and whether the Taildrop receiver is alongside it.
#
#   running, receiver up    -> "[ ✔ tailscaled running · Taildrop ready ]"
#   running, receiver down  -> "[ ✔ tailscaled running · receiver down ]"
#   stopped                 -> "[ ✘ tailscaled stopped ]"
TS_MODULE_STATE_FILE="${TS_RUN_DIR}/module.state"

# Opt in only. A policy failure must never stop the daemon or supervisor.
ts_bypass() {
	[ -s "$TS_DIR/bypass.conf" ] || return 0
	_result=$("$TS_BIN_DIR/ts-bypass" "$1" 2>&1) || {
		printf '%s\n' "$_result" >>"$TS_RUN_LOG_FILE" 2>/dev/null || true
	}
}

ts_language() {
	_ts_locale="$(getprop persist.sys.locale 2>/dev/null || true)"
	[ -n "$_ts_locale" ] || _ts_locale="$(getprop ro.product.locale 2>/dev/null || true)"
	TS_ZH=0
	case "$(printf '%s' "${_ts_locale%%,*}" | tr '[:upper:]_' '[:lower:]-')" in
		zh|zh-hans|zh-hans-*|zh-cn|zh-cn-*|zh-sg|zh-sg-*|zh-my|zh-my-*) TS_ZH=1 ;;
	esac
}
ts_language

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
		if [ -r "$TS_RUN_DIR/receive.pid" ] && read -r _rxpid < "$TS_RUN_DIR/receive.pid" &&
		   [ -r "/proc/$_rxpid/comm" ] && [ "$(cat "/proc/$_rxpid/comm")" = keepalive.sh ]; then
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
	ts_language
	_want="$1"
	_desc="$(ts_module_desc "$_want")" || return 0
	_desc="$_desc$(ts_text 'Runs the Tailscale daemon on a rooted phone, with an app for sending files and a desktop integration.' '在已获取 Root 权限的手机上运行 Tailscale 守护进程，支持通过应用发送文件和桌面集成。')"

	# The full description, as the file actually has it now.
	#
	# Not what we last wrote: after a reboot the file and our memory of it
	# can both be stale -- the description says "running" from yesterday,
	# and the state file says "running" too, so comparing the two would
	# agree with a lie. The file is the only thing the root manager reads.
	_have=""
	if [ -f "$TS_MOD_PROP" ]; then
		_have="$(sed -n 's/^description=//p' "$TS_MOD_PROP" 2>/dev/null | head -1)"
	fi
	[ "$_have" = "$_desc" ] && return 0

	mkdir -p "$TS_RUN_DIR" 2>/dev/null
	echo "$_want" > "$TS_MODULE_STATE_FILE" 2>/dev/null || true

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

# ---------------------------------------------------------------------------
# CLI symlink
# ---------------------------------------------------------------------------
# The `tailscale` CLI is the same binary as `tailscaled`. Upstream's
# createTailscaleSymlink() tries to maintain this itself, but it derives the
# link from os.Executable(), and because we install atomically via rename the
# running daemon can end up resolving to a replaced inode. That has been
# observed leaving `tailscale -> tailscaled.prev`, which makes every
# `tailscale` invocation silently run the OLD binary (wrong version, wrong
# update feed). Repair it explicitly wherever we start or update the daemon.
ensure_cli_symlink() {
	[ -f "${TS_BIN_DIR}/tailscaled" ] || return 0
	[ "$(readlink "${TS_BIN_DIR}/tailscale" 2>/dev/null || true)" = "tailscaled" ] && return 0
	ln -sf "tailscaled" "${TS_BIN_DIR}/tailscale" 2>/dev/null || true
	return 0
}

. "$TS_SCRIPTS_DIR/release.sh"

# Reuse status already read by the UI. Only test address families assigned to
# this node with an online peer. An empty tailnet may have no peer routes.
ts_health() {
	local json flags family
	json="$1"
	flags="$(printf '%s' "$json" | "$TS_BIN_DIR/jq" -er '
		if (.BackendState // "") == "" then error("no backend")
		elif .BackendState != "Running" then "inactive"
		elif (.Self.Online != true) then "offline"
		else
		  [.Peer[]? | select(.Online) | .TailscaleIPs[]? | contains(":")] as $peers |
		  ["tun", (.Self.TailscaleIPs[]? | contains(":") as $v6 |
		    select($peers | index($v6) != null) | if $v6 then "6" else "4" end)] | unique | join(" ")
		end' 2>/dev/null)" || { echo localapi; return; }
	case "$flags" in inactive|offline) echo "$flags"; return ;; esac
	ip link show dev tailscale0 2>/dev/null | grep -Eq '<([^>]*,)?UP[,>]' || { echo tun; return; }
	for family in $flags; do
		[ "$family" = tun ] && continue
		if ! ip "-$family" rule show 2>/dev/null | grep -Eq 'lookup 52([[:space:]]|$)' ||
		   ! ip "-$family" route show table 52 2>/dev/null | grep -Eq 'dev tailscale0([[:space:]]|$)'; then
			echo "route$family"
			return
		fi
	done
	echo ok
}

ts_probe() {
	local json
	json="$(timeout 6 "$TS_CLI" status --json 2>/dev/null)" || { echo localapi; return; }
	ts_health "$json"
}

# latest_version — newest published Android build, or empty if unreachable.
latest_version() {
	feed_field '.version // empty'
}

# When the current feed entry was published, as a unix timestamp.
#
# An epoch integer rather than ISO-8601 on purpose: Android's toybox date has no
# `-d`, so parsing a formatted timestamp would fail on the one machine that
# needs it. An absent or empty field means "settled", so an older feed file can
# never block updates.
# The feed, fetched once per operation.
#
# Everything below reads FEED_JSON rather than calling the network again. The
# decision "is there an update" and the install "fetch this exact release" must
# be made from the same bytes: two fetches can disagree, and the second can
# simply fail, which on the device surfaced as an update that was decided on
# and then not installed.
FEED_JSON=""

fetch_feed() {
	[ -n "$FEED_JSON" ] && return 0
	local _ts_feed _ts_repo
	FEED_ERROR=feed-unreachable
	_ts_feed="$(ts_fetch "$TS_LATEST_URL" 20 2>/dev/null)" || return 1
	FEED_ERROR=feed-invalid
	_ts_repo="$(printf '%s' "$_ts_feed" | "$TS_BIN_DIR/jq" -er '.repo // empty' 2>/dev/null)" || return 1
	[ "$(printf '%s' "$_ts_repo" | tr '[:upper:]' '[:lower:]')" = "$(printf '%s' "$TS_UPDATE_REPO" | tr '[:upper:]' '[:lower:]')" ] || return 1
	if printf '%s' "$_ts_feed" | "$TS_BIN_DIR/jq" -e '.status=="unpublished"' >/dev/null; then
		FEED_ERROR=unpublished
		return 1
	fi
	printf '%s' "$_ts_feed" | "$TS_BIN_DIR/jq" -e '
		(.version | test("^[0-9]+(\\.[0-9]+){2,3}$")) and
		.tag == ("v"+.version+"-android") and .assets.arm64 == ("tailscale_"+.version+"_arm64.tgz")
	' >/dev/null 2>&1 || return 1
	FEED_ERROR=""
	FEED_JSON="$_ts_feed"
}

feed_field() {
	fetch_feed || return 1
	printf '%s' "$FEED_JSON" | "${TS_BIN_DIR}/jq" -r "$1" 2>/dev/null
}

# The release the feed names, e.g. v1.104.1-android.
#
# The tag and the repository are both read from the feed rather than assumed.
# A repo that publishes both module zips and daemon builds makes
# /releases/latest ambiguous, which is exactly what broke the installer.
latest_release_tag() {
	feed_field '.tag // empty'
}

# Which repository that release lives in. fetch_feed checks the declared owner.
latest_repo() {
	feed_field '.repo // empty'
}

latest_published_epoch() {
	feed_field '.publishedAtEpoch // empty'
}

# Take the current time. 24-hour, so there is no AM/PM to lose: busybox
# date on Android does not understand the GNU-only %P, which made every log
# line and the module description read "7:28 " with the half of the clock
# missing.
CURRENT_TIME=$(date +"%H:%M:%S" 2>/dev/null || echo "--:--:--")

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
			TS_RECEIVE_INTERVAL) if [ "$value" -le 60 ]; then TS_RECEIVE_INTERVAL="$value"; fi ;;
			TS_HEALTH_CYCLES) if [ "$value" -le 4 ]; then TS_HEALTH_CYCLES="$value"; fi ;;
			TS_UPDATE_INTERVAL_HOURS) if [ "$value" -le 168 ]; then TS_UPDATE_INTERVAL_HOURS="$value"; fi ;;
		esac
	done < "$TS_DIR/runtime.conf"
	return 0
}
ts_runtime
export TS_RECEIVE_INTERVAL="${TS_RECEIVE_INTERVAL:-45}"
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
  # Add messages to time and parameters
  message="${CURRENT_TIME} [$1]: $2"
  if [ -z "$color" ]; then
    echo "${CURRENT_TIME} [Debug]: $1 $2" >>${TS_RUN_LOG_FILE} 2>&1 || true
    return
  fi
  if [ -t 1 ]; then
    # Prints messages to the console
    if [ "$TS_ZH" = 1 ] && [ -n "${3:-}" ]; then
      echo "${color}${CURRENT_TIME} [$1]: $3${normal}" || true
    else
      echo "${color}${message}${normal}" || true
    fi
    echo "${message}" >>${TS_RUN_LOG_FILE} 2>&1 || true
  else
    # Print messages to a log file
    echo "${message}" >>${TS_RUN_LOG_FILE} 2>&1 || true
  fi
}

[ -n "${DEBUG:-}" ] && set -u && set -x && PS4='+ ${0##*/}:${LINENO}: ' || true