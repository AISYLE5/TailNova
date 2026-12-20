#!/system/bin/sh
TS_SCRIPTS="/data/adb/tailscale/scripts"
TS_RUN_DIR="/data/adb/tailscale/run"

mkdir -p "$TS_RUN_DIR" 2>/dev/null

# Wait for the boot to complete -- but not forever. The property is compared
# for exactly "1", so a device that reports "01", or a boot where it never
# arrives, used to hang this loop with no daemon started and nothing in the
# log to say why. Five minutes is far longer than any real boot needs.
waited=0
while [ "$(getprop sys.boot_completed)" != "1" ]; do
	sleep 1
	waited=$((waited + 1))
	if [ "$waited" -ge 300 ]; then
		echo "$(date +'%H:%M:%S' 2>/dev/null) [Warning]: boot did not complete after 300s; starting anyway" \
			>>"${TS_RUN_DIR}/runs.log" 2>/dev/null
		break
	fi
done

exec "$TS_SCRIPTS/start.sh"
