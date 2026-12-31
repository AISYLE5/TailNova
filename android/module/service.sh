#!/system/bin/sh
umask 077
cd /data/adb/tailscale || exit 1
if [ -e .install-transaction/prepared ] && [ ! -e .install-transaction/committed ] && [ ! -e .install-transaction/restored ]; then
    echo "TailNova installation interrupted; reinstall the module to recover." >&2
    exit 1
fi
mkdir -p run || exit 1
bin/tn-guard boot </dev/null >>run/runs.log 2>&1 &
