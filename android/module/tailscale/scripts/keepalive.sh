#!/system/bin/sh
#
# Supervisor for the daemon and the Taildrop receiver.
#
# The boot script runs once. Anything that killed the daemon after that left
# the phone with no Tailscale at all: no daemon, no receiver, and nothing
# anywhere saying so. The only symptom was the app reporting that the local
# socket was refused, which reads like a broken module rather than a process
# that is simply not running.
#
# Supervision and delivery share one timed wait and one system watcher.
#
# Two things are respected, because the user asked for them:
#
#   - the `disable` file in the module directory switches the daemon off;
#   - a daemon that was switched off on purpose (the app's toggle) is left
#     alone, which is why tailscaled.service records the wanted state.
#
# Started detached by start.sh, so it outlives the boot script. It is run
# without `set -e` on purpose: a failed `pgrep` is an ordinary answer, not a
# reason to end the loop.

DIR=$(dirname "$(realpath "$0")")
# shellcheck source=../settings.sh
. "$DIR"/../settings.sh

set +e

# How often to look. Short enough that a dead daemon is noticed quickly,
# long enough that the check costs nothing measurable.
INTERVAL=30

pid_matches() {
	local pid comm
	[ -r "$TS_RUN_DIR/$1.pid" ] && read -r pid < "$TS_RUN_DIR/$1.pid" &&
		[ -r "/proc/$pid/comm" ] && read -r comm < "/proc/$pid/comm" &&
		[ "$comm" = "$2" ] && kill -0 "$pid" 2>/dev/null
}

daemon_running() {
	# The name, not the command line: see the note in tailscaled.api. A
	# false match here means the supervisor thinks a dead daemon is alive
	# and never restarts it, which is the one thing it is for.
	pid_matches tailscaled tailscaled || busybox pgrep -x tailscaled >/dev/null 2>&1
}

log_keepalive() {
	mkdir -p "${TS_RUN_DIR}" 2>/dev/null
	echo "$(date +%T) [${1}]: ${2}" >>"${TS_RUN_LOG_FILE}" 2>/dev/null
}

# The update check, every few hours.
#
# The boot script runs it once, and at boot the network is usually not up
# yet. The updater waits for the feed now, but a phone that stays offline
# for longer than that would still miss the check until its next boot.
# This is the second chance.
# How many of the supervisor's cycles make an hour, and how many hours
# between update checks.
_UPDATE_CHECK_HOURS="${TS_UPDATE_CHECK_EVERY_HOURS:-$TS_UPDATE_INTERVAL_HOURS}"
_CYCLES_PER_HOUR=$(( 3600 / INTERVAL ))
[ "$_CYCLES_PER_HOUR" -ge 1 ] || _CYCLES_PER_HOUR=1
_UPDATE_EVERY=$(( _CYCLES_PER_HOUR * _UPDATE_CHECK_HOURS ))
_since_update=0
_failures=0
_cooldown=0
_next_probe=0
_network=

monitor_health() {
	[ "$_cooldown" -le 0 ] || _cooldown=$((_cooldown - 1))
	if [ "$_want_daemon" = 1 ] && [ "$_cooldown" = 0 ]; then
		if [ "$_next_probe" -gt 0 ] && [ "$_failures" = 0 ]; then
			_next_probe=$((_next_probe - 1))
		else
			ts_module_status running
			_next_probe=$((TS_HEALTH_CYCLES - 1))
			probe="$(ts_probe)"
			case "$probe" in
				localapi|tun|route4|route6)
					_failures=$((_failures + 1))
					log_keepalive Warning "Health: $probe ($_failures/3)"
					if [ "$_failures" -ge 3 ]; then
						# A running updater owns recovery during replacement.
						(
							exec 9>"$TS_RUN_DIR/update.lock"
							busybox flock -n 9 9>&9 || exit 0
							"$TS_SCRIPTS_DIR/tailscaled.service" refresh 6>&- 7>&-
						) >>"$TS_RUN_LOG_FILE" 2>&1
						_failures=0
						_cooldown=20
					fi ;;
				*) _failures=0 ;;
			esac
		fi
	else
		_next_probe=0
		_failures=0
	fi
}

supervise() {
	wanted=running
	if [ -f "$TS_RUN_DIR/daemon.wanted" ]; then read -r wanted < "$TS_RUN_DIR/daemon.wanted"; fi
	_since_update=$((_since_update + 1))
	if [ "$TS_UPDATE_AUTO" = true ] && [ "$_since_update" -ge "$_UPDATE_EVERY" ] && [ ! -f "$TS_MOD_DIR/disable" ] && [ "$wanted" = running ]; then
		_since_update=0
		log_keepalive "Info" "Checking for a newer daemon."
		"${TS_SCRIPTS_DIR}/tailscaled.update" run --scheduled 6>&- 7>&- </dev/null >>"${TS_RUN_LOG_FILE}" 2>&1 &
	fi

	# The module's own off switch.
	if [ -f "${TS_MOD_DIR}/disable" ]; then
		ts_clip_sync ""
		ts_bypass clear
		# Also stop a daemon that is still up. The inotify watcher normally
		# does this the moment the file appears, but it is a separate process
		# and may itself be dead -- and then disabling the module would leave
		# Tailscale running, which is the opposite of what the toggle says.
		if daemon_running; then
			"${TS_SCRIPTS_DIR}/tailscaled.service" stop >>"${TS_RUN_LOG_FILE}" 2>&1
		fi
		ts_module_status stopped
		return
	fi

	# Whether the user wants the daemon up. A stopped daemon is not a
	# stopped module: the receiver and the supervisor are module work, and
	# they are looked after in every cycle the module is enabled.
	_want_daemon=1
	if [ "$wanted" != "running" ]; then
		_want_daemon=0
	fi

	if ! daemon_running; then
		ts_clip_sync ""
		_next_probe=0
		_failures=0
		# Say so before trying to fix it. The root manager shows this state in
		# its module list, and a line that still said "running" while the
		# daemon was gone is worse than no line at all.
		if [ "$_want_daemon" != "1" ]; then
			# Stopped on purpose. Saying so rather than starting the
			# thing the user just asked to stop is the entire difference
			# between supervision and nagging.
			ts_module_status stopped
		else
			log_keepalive "Warning" "tailscaled was not running; starting it again."
			"${TS_SCRIPTS_DIR}/tailscaled.service" recover 6>&- 7>&- >>"${TS_RUN_LOG_FILE}" 2>&1
			sleep 5
			# Say plainly whether it came back. A restart that silently fails is
			# the same invisible failure this whole script exists to prevent.
			if daemon_running; then
				ts_module_status running
				log_keepalive "Info" "tailscaled is running again."
			else
				ts_module_status stopped
				log_keepalive "Error" "tailscaled did not come back up."
			fi
		fi
	else
		# Check address changes even between full local API / route probes.
		network="$(ip -o addr show up 2>/dev/null | awk '{print $2,$3,$4}')"
		if [ "$_want_daemon" = 1 ]; then ts_clip_sync "$network"; else ts_clip_sync ""; fi
		if [ "$network" != "$_network" ]; then
			_network="$network"
			_next_probe=0
		fi
		monitor_health
	fi

	# Repair lost ts-input rules and follow Android network/table changes.
	if [ -s "$TS_DIR/bypass.conf" ]; then
		if [ "$_want_daemon" = 1 ] && daemon_running; then
			ts_bypass sync
		else
			ts_bypass clear
		fi
	fi
}
. "$DIR/tailscaled.receive"
case "${1:-}" in
    probe)
        daemon_running || exit 1
        ts_clip_sync "$(ip -o -4 addr show dev tailscale0 up 2>/dev/null | awk '{print $2,$3,$4}')"
        if [ -s "$TS_DIR/bypass.conf" ] && ! "$TS_BIN_DIR/tb-guard" online </dev/null >/dev/null; then ts_bypass sync; fi
        case "$(ts_probe)" in localapi|tun|route4|route6) exit 1 ;; esac
        exit 0 ;;
    repair)
        exec 9>"$TS_RUN_DIR/update.lock"
        busybox flock -n 9 9>&9 || exit 0
        exec "$DIR/tailscaled.service" refresh ;;
esac
if [ "${1:-}" != legacy ] && [ -x "$TS_BIN_DIR/tb-guard" ]; then
    export TS_DROP_DIR
    exec "$TS_BIN_DIR/tb-guard" serve
fi
run_receiver
