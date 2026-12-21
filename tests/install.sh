#!/usr/bin/env bash
# Exercise the packaged installer with fake Android commands in a private tree.
set -euo pipefail
ZIPFILE="$(realpath "$1")"
command unzip -p "$ZIPFILE" customize.sh | cmp - android/module/customize.sh
command unzip -p "$ZIPFILE" tailscale/scripts/release.sh | cmp - android/module/tailscale/scripts/release.sh
mkdir -p build
TMPDIR=$(mktemp -d "$PWD/build/install.XXXXXX")
MODPATH="$TMPDIR/module"
BOOTMODE=true KSU=false ARCH=arm64
mkdir "$MODPATH"
cd "$TMPDIR"
command unzip -p "$ZIPFILE" customize.sh |
    sed 's|/data/adb/tailscale|./private|g; s|^( \. "$MODPATH/service.sh" )$|test -x "$MODPATH/service.sh"|' > install.sh
grep -q '^TS_DIR="./private"$' install.sh
grep -Fxq 'test -x "$MODPATH/service.sh"' install.sh
if grep -q '/data/adb/' install.sh; then exit 1; fi
getprop() { echo zh-CN; }
ui_print() { printf '%s\n' "$1"; }
abort() { echo "$1" >&2; exit 1; }
pm() { printf '%s\n' "$*" >> pm.log; }
set_perm() { test -e "$1"; printf '%s %s\n' "$1" "$4" >> modes; chmod "$4" "$1"; }
set_perm_recursive() { test -d "$1"; }
ln() { printf '%s\n' "$*" >> links; }
unzip() {
    command unzip "$@" || return 1
    if [[ $3 == 'tailscale/bin/*-arm64' ]]; then
        for binary in tailscaled; do
            test -s "$5/$binary-arm64" || return 1
            mv "$5/$binary-arm64" "$5/$binary.elf"
            printf '%s\n' '#!/bin/sh' 'case "$1" in --tailnova-info) echo TailNova-ABI-4 1.106.6 ;; *) exit 1 ;; esac' > "$5/$binary-arm64"
        done
    fi
}
source ./install.sh
test "$(cat pm.log)" = 'install -r -g ./private/app/TailNova.apk'
grep -Fxq './private/clipboard/bridge.dex.new 0400' modes
grep -Fxq -- '-sf tailscaled ./private/bin/tailscale' links
test ! -e private/bin/jq
test -x "$MODPATH/uninstall.sh"
for alias in tailscaled.service tailscaled.update; do
    grep -Fxq -- "-sf ./private/bin/tn-guard $MODPATH/system/bin/$alias" links
done
test ! -d private/scripts
test -s private/clipboard/bridge.dex
test -s private/bin/tn-guard
test ! -e "$MODPATH/app"
test ! -e private/backups
command unzip -p "$ZIPFILE" app/TailNova.apk | cmp - private/app/TailNova.apk
echo 'Fresh full installation fixture: PASS'
