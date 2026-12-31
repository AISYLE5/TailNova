#!/bin/sh
# Offline installer checks. No root manager, live service or network is used.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
. "$root/android/module/tailscale/scripts/release.sh"
fail(){ echo "FAIL: $*" >&2;exit 1; }
# Transport cannot silently drop resource limits.
curl(){ printf '%s\n' "$*"; }
args=$(ts_fetch https://fixture/asset 22 1234)
case "$args" in *"--proto '=https'"*) :;; esac
case "$args" in *"--max-time 22 --max-filesize 1234"*) :;; *) fail "missing download bounds";; esac
unset -f curl
work=$(mktemp -d "${TMPDIR:-/tmp}/tailnova-module.XXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
export root work
python3 - <<'PY'
import os,pathlib,zipfile
repo=pathlib.Path(os.environ['root']);work=pathlib.Path(os.environ['work'])
fixed={
 'module.prop':b'id=tailnova\ndescription=test\n', 'service.sh':b'#!/bin/sh\nexit 0\n', 'uninstall.sh':b'#!/bin/sh\nexit 0\n','LICENSE':b'test\n',
 'tailscale/scripts/release.sh':(repo/'android/module/tailscale/scripts/release.sh').read_bytes(),
 'tailscale/bin/tn-guard-arm64':b'#!/bin/sh\nexit 0\n', 'tailscale/bin/tn-verify-arm64':b'#!/bin/sh\nexit 1\n',
 'tailscale/bin/tailscaled-arm64':b'#!/bin/sh\n[ "$1" = --tailnova-info ] && echo TailNova-ABI-1 1.2.3 1\n',
 'app/TailNova.apk':b'PK\x03\x04fixture', 'tailscale/clipboard/bridge.dex':b'dex\nfixture',
}
for name in ('valid','broken','oldabi'):
 with zipfile.ZipFile(work/f'{name}.zip','w') as z:
  for entry,data in fixed.items():
   if name=='broken' and entry=='tailscale/clipboard/bridge.dex':continue
   if name=='oldabi' and entry=='tailscale/bin/tailscaled-arm64':data=data.replace(b'TailNova-ABI-1',b'TailNova-ABI-4')
   z.writestr(entry,data)
PY
sed "s|/data/adb/tailscale|$work/private|g" "$root/android/module/customize.sh" > "$work/install.sh"
# Install in a subprocess: the module manager's abort/EXIT trap semantics.
cat > "$work/run.sh" <<'RUN'
#!/bin/sh
set -eu
BOOTMODE=true KSU=false ARCH=arm64 TMPDIR="$work" MODPATH="$work/module" ZIPFILE="$work/$1.zip"
mkdir -p "$MODPATH"
getprop(){ echo en-US; }
ui_print(){ printf '%s\n' "$1"; }
abort(){ printf '%s\n' "$1" >&2;exit 1; }
pm(){ printf '%s\n' "$*" >> "$work/pm.log"; }
set_perm(){ chmod "$4" "$1"; }
set_perm_recursive(){ chmod "$4" "$1";find "$1" -type f -exec chmod "$5" {} +; }
mv(){
  # A disk/write failure after a previous generation has already been moved.
  case "${2:-}" in *'/.install-transaction/new/clipboard'*) if [ "${FAULT:-}" = replace ]; then return 1; fi;; esac
  command mv "$@"
}
. "$work/install.sh"
RUN
chmod +x "$work/run.sh"
"$work/run.sh" valid >/dev/null || fail "fresh install"
[ -x "$work/private/bin/tailscaled" ] && [ -s "$work/private/clipboard/bridge.dex" ] || fail "missing installed payload"
[ ! -d "$work/private/.install-transaction" ] || fail "fresh transaction leaked"
printf 'old app\n' > "$work/private/app/marker"
printf 'old clipboard\n' > "$work/private/clipboard/marker"
printf 'private user data\n' > "$work/private/state.user"
cat > "$work/private/bin/tn-guard" <<'GUARD'
#!/bin/sh
printf '%s\n' "$*" >> "$work/guard.log"
exit 0
GUARD
chmod +x "$work/private/bin/tn-guard"
if "$work/run.sh" broken >/dev/null 2>&1; then fail "accepted incomplete package";fi
if "$work/run.sh" oldabi >/dev/null 2>&1; then fail "accepted previous ABI";fi
[ ! -e "$work/guard.log" ] || fail "stopped service before component preflight"
[ -s "$work/private/app/marker" ] || fail "preflight modified previous package"
if FAULT=replace "$work/run.sh" valid >/dev/null 2>&1; then fail "accepted interrupted replacement";fi
[ -s "$work/private/app/marker" ] && [ -s "$work/private/clipboard/marker" ] && [ -s "$work/private/state.user" ] || fail "rollback lost old files"
[ ! -e "$work/private/.install-transaction" ] || fail "rollback journal retained"
grep -qx 'service shutdown' "$work/guard.log" && grep -qx 'service start' "$work/guard.log" || fail "rollback did not restart old service"
# Interrupted process after app/bin directory moves, before the next generation
# is complete. A subsequent valid install must first restore the old generation.
txn="$work/private/.install-transaction"
mkdir -p "$txn/old" "$txn/new"
for part in app bin clipboard run; do : > "$txn/had-$part";done
: > "$txn/prepared"; : > "$txn/moving"; : > "$txn/resume"
mv "$work/private/app" "$txn/old/app"; mv "$work/private/bin" "$txn/old/bin"
mkdir "$work/private/app";printf 'partial' > "$work/private/app/partial"
"$work/run.sh" valid >/dev/null || fail "recovery after interruption"
[ ! -e "$txn" ] || fail "interrupted installation journal retained"
[ ! -e "$work/private/app/marker" ] && [ -s "$work/private/state.user" ] || fail "replacement did not commit or touched user data"
echo 'PASS module preflight, replacement and rollback'
