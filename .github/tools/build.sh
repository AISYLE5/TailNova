#!/usr/bin/env bash
# Package both module variants using the same release feed as the installer.
set -euo pipefail
cd "$(dirname "$0")/../.."
. android/module/tailscale/scripts/release.sh

installer=$(sed -n 's/^TS_BIN_REPO="\([^"]*\)"$/\1/p' android/module/customize.sh)
repo="${TS_BIN_REPO:-$installer}"
[[ -n "$repo" && "${installer,,}" == "${repo,,}" ]] || {
	echo "Installer and build must use the same release repository" >&2
	exit 1
}
feed=$(ts_fetch "${TS_BIN_FEED:-https://raw.githubusercontent.com/$repo/main/tailscale-latest.json}")
version=$(jq -er --arg repo "$repo" '
	select((.repo | ascii_downcase) == ($repo | ascii_downcase)) |
	select(.version | test("^[0-9]+(\\.[0-9]+){2,3}$")) |
	select(.tag == ("v"+.version+"-android") and .assets.arm64 == ("tailscale_"+.version+"_arm64.tgz")) |
	.version' <<<"$feed") || {
	echo "Missing or invalid ARM64 release in the pinned feed" >&2
	exit 1
}

export TS_SEED_DIR
TS_SEED_DIR=$(mktemp -d)
base="https://github.com/$repo/releases/download/v$version-android"
verified_asset "$base" "tailscale_${version}_arm64.tgz" "$TS_SEED_DIR/daemon.tgz"
tar -xzf "$TS_SEED_DIR/daemon.tgz" -C "$TS_SEED_DIR" tailscaled
mv "$TS_SEED_DIR/tailscaled" "$TS_SEED_DIR/tailscaled-arm64"
verified_asset "$base" jq-aarch64-linux-android "$TS_SEED_DIR/jq-arm64"
chmod 0755 "$TS_SEED_DIR/"*-arm64
./tools/build-module.sh --full
