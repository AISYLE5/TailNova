#!/usr/bin/env bash
# Build the installable module zip.
#
#   tools/build-module.sh            slim zip (installer downloads tailscaled)
#   tools/build-module.sh --full     also bundle the daemon + jq, for offline installs
#
# The app APK is always bundled and installed by customize.sh, so a flash gives
# you a working interface with no second download.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
root="$(dirname "$here")"
module="$root/android/module"
app="$root/android/app"
dist="$root/dist"
stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT

FULL=0
[ "${1:-}" = "--full" ] && FULL=1

version="$(sed -n 's/^version=//p' "$module/module.prop")"
name="Tailscaled-Reborn-${version}"

say() { printf '%s\n' "$*"; }

apk="$app/build/TailBridge.apk"
say "==> building TailBridge"
"$app/build.sh" >/dev/null
[ -f "$apk" ] || { say "!! app APK missing"; exit 1; }

apk_version=""
# Find aapt/aapt2 on PATH, or in the SDK build-tools. Neither is on PATH in
# GitHub's android-actions setup, so this guard used to be skipped exactly
# where it mattered.
_aapt=""
for _c in aapt aapt2; do
	command -v "$_c" >/dev/null 2>&1 && { _aapt="$_c"; break; }
done
if [ -z "$_aapt" ]; then
	_sdk="${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$HOME/Android/Sdk}}"
	for _c in aapt aapt2; do
		_f="$(find "$_sdk/build-tools" -maxdepth 2 -type f -name "$_c" 2>/dev/null | sort -V | tail -1)"
		[ -n "$_f" ] && { _aapt="$_f"; break; }
	done
fi
if [ -n "$_aapt" ]; then
	apk_version="$("$_aapt" dump badging "$apk" 2>/dev/null |
		sed -n "s/.*versionName='\([^']*\)'.*/\1/p" | head -1)"
fi
if [ -n "$apk_version" ] && [ "$apk_version" != "$version" ]; then
	say "!! the app reports $apk_version but module.prop says $version"
	say "!! rebuild android/app/build.sh after changing the version, then retry"
	exit 1
fi

# --- stage -------------------------------------------------------------------
say "==> staging"
# Shared with the Windows packager. Paths are relative to the ZIP root.
while IFS= read -r file; do
	mkdir -p "$stage/$(dirname "$file")"
	cp "$module/$file" "$stage/$file"
done < "$here/module-files.txt"
cp "$root/LICENSE" "$root/docs/THIRD-PARTY-NOTICES.md" "$stage/"
mkdir -p "$stage/app" "$stage/tailscale/clipboard"
cp "$apk" "$stage/app/TailBridge.apk"
cp "$app/build/module-dex/classes.dex" "$stage/tailscale/clipboard/bridge.dex"

# Both packages need the port-aware policy helper. The slim installer
# only downloads tailscaled and jq.
mkdir -p "$stage/tailscale/bin"
( cd "$root/android/bypass" && CGO_ENABLED=0 GOOS=linux GOARCH=arm64 \
	go build -trimpath -ldflags="-s -w" -o "$stage/tailscale/bin/ts-bypass-arm64" . )

"${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME}/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android26-clang++" \
    -std=c++20 -Oz -Wall -Werror -fno-exceptions -fno-rtti -nostdlib++ -Wl,-z,max-page-size=16384 -s \
    "$root/android/guard/guard.cpp" -o "$stage/tailscale/bin/tb-guard-arm64"

# --- sanity: never ship a package that cannot install -----------------------
chmod +x "$stage/tailscale/scripts/"*
fail() { say "!! $1"; exit 1; }

# Everything Magisk/KernelSU runs at install time or boot must parse, or the
# device silently ends up with a half-installed module.
for f in "$stage"/*.sh "$stage/tailscale/settings.sh" "$stage/tailscale/scripts/"*; do
	[ -f "$f" ] || continue
	sh -n "$f" 2>/dev/null || fail "shell syntax error in ${f#$stage/}"
done

# A stray CR turns every line into a syntax error on the device. Only text
# files are checked; the APK is binary and will of course match.
crlf=$(find "$stage" -type f \
	\( -name '*.sh' -o -name '*.prop' -o -name '*.json' -o -name '*.md' -o -name 'LICENSE' \) \
	-exec grep -lU $'\r' {} + 2>/dev/null || true)
[ -z "$crlf" ] || fail "CRLF line endings in: $(echo "$crlf" | tr '\n' ' ')"

for req in module.prop customize.sh service.sh uninstall.sh \
	   META-INF/com/google/android/update-binary \
	   META-INF/com/google/android/updater-script \
	   tailscale/settings.sh app/TailBridge.apk \
	   tailscale/scripts/keepalive.sh \
	   tailscale/scripts/tailscaled.service \
	   tailscale/scripts/tailscaled.receive tailscale/scripts/tailscaled.clipboard \
	   tailscale/clipboard/bridge.dex tailscale/bin/ts-bypass-arm64 tailscale/bin/tb-guard-arm64; do
	[ -e "$stage/$req" ] || fail "missing $req"
done

[ -s "$stage/service.sh" ] && [ -s "$stage/tailscale/scripts/keepalive.sh" ] || fail "empty boot script"
# The APK is the only interface this fork has, so an empty one is a broken zip.
[ -s "$stage/app/TailBridge.apk" ] || fail "app APK is empty"
unzip -l "$stage/app/TailBridge.apk" | grep -q 'classes.dex' || fail "app APK has no classes.dex"

say "    checks passed"

# Magisk and KernelSU execute uninstall.sh as a program, not through sh, so a
# non-executable one fails with permission denied: the module is removed and
# everything it installed -- including the TailBridge app -- stays behind.
chmod +x "$stage"/*.sh

say "==> zipping"
mkdir -p "$dist"
# zip updates an existing archive in place and retains obsolete entries.
# Always assemble a fresh archive outside the staged directory.
pack() {
	local output="$dist/$name$1.zip"
	local archive="$dist/.$name$1.$$.zip"
	( cd "$stage" && zip -qr9 "$archive" . -x '.*' )
	unzip -tq "$archive" >/dev/null
	mv -f "$archive" "$output"
	say "Built $output"
}
pack ""
if [ "$FULL" = 1 ]; then
	seed="${TS_SEED_DIR:-$root/build/seed-bin}"
	for bin in tailscaled-arm64 jq-arm64; do
		[ -s "$seed/$bin" ] || fail "$bin missing from $seed"
		cp "$seed/$bin" "$stage/tailscale/bin/$bin"
	done
	pack -full
fi
say ""
say "Done."