#!/system/bin/sh
root=/data/adb/tailscale
if [ -x "$root/bin/tn-guard" ]; then
    "$root/bin/tn-guard" service shutdown || exit 1
fi

rm -rf /data/adb/tailscale

if pm path com.aisyle.tailnova >/dev/null 2>&1; then
    pm uninstall com.aisyle.tailnova
fi

exit 0
