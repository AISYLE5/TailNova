#!/bin/sh
# Exercise production functions with private fixtures. No device, network or service actions.
set -eu
scripts="$PWD/android/module/tailscale/scripts"
mkdir -p build
work=$(mktemp -d build/module-test.XXXXXX)
cd "$work"
. "$scripts/release.sh"
feed='{"repo":"owner/project","version":"1.2.3","tag":"v1.2.3-android","assets":{"arm64":"tailscale_1.2.3_arm64.tgz"}}'
test "$(echo "$feed" | feed_version Owner/Project)" = 1.2.3
if echo "$feed" | feed_version Another/Project; then exit 1; fi
if echo "$feed" | sed 's/_arm64/_arm/' | feed_version owner/project; then exit 1; fi
(
	printf sample > source
	sum=$(sha256sum < source | cut -d' ' -f1)
	ts_fetch() {
		case "$1" in
			*/SHA256SUMS) printf '%s\n' "$manifest" ;;
			*/asset) cat source ;;
			*) return 1 ;;
		esac
	}
	manifest="$sum  asset"
	verified_asset https://fixture asset output
	cmp source output
	for manifest in "" "$sum  different" "bad  asset" "$sum  asset
$sum  asset"; do
		if verified_asset https://fixture asset output; then exit 1; fi
	done
	manifest="$sum  asset"
	printf changed > source
	if verified_asset https://fixture asset output; then exit 1; fi
	sha256sum() { return 1; }
	if verified_asset https://fixture asset output; then exit 1; fi
)
echo "Mandatory release checks: PASS"
