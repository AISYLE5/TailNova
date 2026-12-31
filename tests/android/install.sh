#!/usr/bin/env bash
# Exercise the packaged installer with fake Android commands in a private tree.
set -euo pipefail

if [[ $# -lt 1 || $# -gt 3 || ! -f "$1" ]]; then
    echo "usage: $0 FULL_ZIP | SLIM_ZIP CORE_DIR [SIGNED_FEED]" >&2
    exit 2
fi
ZIPFILE="$(realpath "$1")"
candidate=""
if [[ $# -ge 2 ]]; then candidate="$(realpath "$2")"; fi
signed_feed=""
if [[ $# == 3 ]]; then signed_feed="$(realpath "$3")"; fi
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"
# Installing changes POSIX modes; a Windows shared folder may not unlink read-only files.
TMPDIR=$(mktemp -d "${TMPDIR:-/tmp}/tailnova-install.XXXXXX")
MODPATH="$TMPDIR/module"
trap 'cd "$root"; rm -rf "$TMPDIR"' EXIT
trap 'exit 1' HUP INT TERM

fail() {
    echo "FAIL: $*" >&2
    exit 1
}

check_line() {
    grep -Fxq -- "$1" "$2" || fail "missing '$1' in $2"
}

# The packaged installer scripts must be identical to the source tree.
unzip -p "$ZIPFILE" customize.sh | cmp - android/module/customize.sh ||
    fail "packaged customize.sh differs from source"
unzip -p "$ZIPFILE" tailscale/scripts/release.sh | cmp - android/module/tailscale/scripts/release.sh ||
    fail "packaged release.sh differs from source"

# Redirect all device paths into the fixture and skip starting the service.
unzip -p "$ZIPFILE" customize.sh |
    sed 's|/data/adb/tailscale|./private|g; s|^( \. "$MODPATH/service.sh" )$|test -x "$MODPATH/service.sh"|' \
    > "$TMPDIR/install.sh"
check_line 'TS_DIR="./private"' "$TMPDIR/install.sh"
check_line 'test -x "$MODPATH/service.sh"' "$TMPDIR/install.sh"
if grep -q '/data/adb/' "$TMPDIR/install.sh"; then
    fail "device path left in generated installer"
fi

mkdir "$MODPATH"
cd "$TMPDIR"

# Minimal Android environment used by customize.sh.
BOOTMODE=true KSU=false ARCH=arm64
getprop() { echo zh-CN; }
ui_print() { printf '%s\n' "$1"; }
abort() { echo "$1" >&2; exit 1; }
pm() { printf '%s\n' "$*" >> pm.log; }
set_perm() {
    test -e "$1" || fail "set_perm target missing: $1"
    printf '%s %s\n' "$1" "$4" >> modes
    chmod "$4" "$1"
}
set_perm_recursive() { test -d "$1" || fail "set_perm_recursive target missing: $1"; }
ln() { printf '%s\n' "$*" >> links; }

# Keep HTTP requests offline. The slim fixture runs the actual shared verifier
# compiled natively against the candidate's public key or an isolated test key.
if [[ -n "$candidate" ]]; then
    seed="${TS_ANDROID_CORE:-$root/build/seed-bin/tailscaled-arm64}"
    if [[ -n "$signed_feed" ]]; then
        cp "$signed_feed" "$TMPDIR/fixture-feed.json"
        TAILNOVA_RELEASE_PUBLIC_KEY=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["publicKey"])' "$root/tools/release-identity.json")
    else
        python3 "$root/tests/android/check_core.py" "$candidate" --seed "$seed"
        cp "$candidate/latest.json" "$TMPDIR/fixture-feed.json"
        python3 "$root/tools/android/core/feed.py" prepare "$TMPDIR/fixture-feed.json" "$TMPDIR/unused-feed" AISYLE5/TailNova >/dev/null
        openssl genpkey -algorithm ED25519 -out "$TMPDIR/test-signing.pem"
        export TAILNOVA_RELEASE_PUBLIC_KEY=$(openssl pkey -in "$TMPDIR/test-signing.pem" -pubout -outform DER | tail -c 32 | od -An -tx1 -v | tr -d ' \n')
        TAILNOVA_RELEASE_BUILD=0 TAILNOVA_RELEASE_PRIVATE_KEY_FILE="$TMPDIR/test-signing.pem" python3 "$root/tools/core_sign.py" android "$TMPDIR/fixture-feed.json"
    fi
    sed 's/package bridge/package main/' "$root/tools/android/core/bridge/release.go" > "$TMPDIR/release.go"
    cp "$root/tools/android/core/installverify/main.go.fixture" "$TMPDIR/main.go"
    go_tool=$(command -v go || true); [[ -n "$go_tool" ]] || go_tool="$root/build/toolchain/go/bin/go"
    env -u GOOS -u GOARCH GOWORK=off GOFLAGS= GOTOOLCHAIN=local "$go_tool" build -ldflags="-X main.releasePublicKey=$TAILNOVA_RELEASE_PUBLIC_KEY" -o "$TMPDIR/verifier" "$TMPDIR/main.go" "$TMPDIR/release.go"
fi
curl() {
    [[ -n "$candidate" ]] || return 1
    local url="${!#}"
    case "$url" in
        */feeds/android-core-update.json)
            cat "$TMPDIR/fixture-feed.json" ;;
        */core/*.tgz) cat "$candidate/${url##*/}" ;;
        *) return 1 ;;
    esac
}
stub() {
    mv "$1" "$1.elf"
    printf '%s\n' '#!/bin/sh' \
        'case "$1" in --tailnova-info) echo TailNova-ABI-1 1.2.3 1 ;; *) exit 1 ;; esac' > "$1"
}
unzip() {
    command unzip "$@" || return 1
    if [[ ${3:-} == 'tailscale/bin/*-arm64' ]]; then
        if [[ -n "$candidate" ]]; then
            [[ ! -e "$5/tailscaled-arm64" ]] || return 1
            mv "$5/tn-verify-arm64" "$5/tn-verify-arm64.elf"
            cat > "$5/tn-verify-arm64" <<WRAP
#!/bin/bash
set -e
"$TMPDIR/verifier" "\$@"
if [ "\$1" = extract ]; then
    cmp "\$4" "$seed"
    info=\$($TMPDIR/verifier metadata "$TMPDIR/fixture-feed.json")
    read -r version revision rest <<< "\$info"
    printf '%s\n' '#!/bin/sh' "echo TailNova-ABI-1 \$version \$revision" > "\$4.stub"
    mv "\$4.stub" "\$4"
fi
WRAP
        else
            stub "$5/tailscaled-arm64"
        fi
    fi
}

source "$TMPDIR/install.sh"
trap 'cd "$root"; rm -rf "$TMPDIR"' EXIT

check_line 'install -r -g ./private/app/TailNova.apk' pm.log
grep -Eq '/new/clipboard/bridge.dex 0400$' modes || fail 'clipboard mode not restricted'
grep -Eq '^-sf tailscaled .*/new/bin/tailscale$' links || fail 'CLI link not staged'
check_line 'description=tailscaled 已停止' "$MODPATH/module.prop"
for alias in tailscaled.service tailscaled.update; do
    check_line "-sf ./private/bin/tn-guard $MODPATH/system/bin/$alias" links
done

test ! -e private/bin/jq || fail "legacy jq binary was installed"
test ! -d private/scripts || fail "legacy scripts directory was installed"
test ! -e "$MODPATH/app" || fail "APK should not be copied into the module"
test ! -e private/backups || fail "fresh install created a backup"
test -x "$MODPATH/uninstall.sh" || fail "uninstall.sh is not executable"
test -s private/clipboard/bridge.dex || fail "bridge.dex missing"
test -s private/bin/tn-guard || fail "tn-guard missing"
command unzip -p "$ZIPFILE" app/TailNova.apk | cmp - private/app/TailNova.apk ||
    fail "installed APK differs from the packaged APK"

echo 'PASS install'
