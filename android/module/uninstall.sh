#!/system/bin/sh
# Stop only processes owned by this installation. Revalidate the executable
# or complete script argument before escalating, in case a PID was reused.
root=/data/adb/tailscale
owned() {
    case "$2" in
        tb-guard) [ "$(readlink "/proc/$1/exe" 2>/dev/null)" = "$root/bin/tb-guard" ] ;;
        tailscaled)
            case "$(readlink "/proc/$1/exe" 2>/dev/null)" in
                "$root/bin/tailscaled"|"$root/bin/tailscaled (deleted)") return 0 ;;
            esac
            return 1 ;;
        *)
            tr '\0' '\n' < "/proc/$1/cmdline" 2>/dev/null | grep -Fxq "$root/scripts/$2" ;;
    esac
}

stop_owned() {
    local pid
    for pid in $(pgrep -f "$1" 2>/dev/null); do
        [ "$pid" != "$$" ] && owned "$pid" "$1" || continue
        kill "$pid" 2>/dev/null || continue
        sleep 1
        [ -r "/proc/$pid/cmdline" ] && owned "$pid" "$1" && kill -9 "$pid" 2>/dev/null
    done
}

"$root/scripts/tailscaled.service" stop || true
stop_owned tb-guard
stop_owned tailscaled.receive
stop_owned tailscaled

rm -rf /data/adb/tailscale

if pm path com.paras.tailbridge >/dev/null 2>&1; then
    pm uninstall com.paras.tailbridge
fi

exit 0
