#!/system/bin/sh
umask 077
cd /data/adb/tailscale || exit 1
mkdir -p run || exit 1
bin/tn-guard boot </dev/null >>run/runs.log 2>&1 &
