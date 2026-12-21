#!/system/bin/sh
root=/data/adb/tailscale
if [ -x "$root/bin/tb-guard" ]; then
    "$root/bin/tb-guard" service shutdown || exit 1
fi

rm -rf /data/adb/tailscale

if pm path com.paras.tailbridge >/dev/null 2>&1; then
    pm uninstall com.paras.tailbridge
fi

exit 0
