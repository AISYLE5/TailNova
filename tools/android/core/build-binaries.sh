#!/usr/bin/env bash
# Build the Android ARM64 daemon and its release metadata.
set -euo pipefail
valid_tag() { [[ "$1" =~ ^v(0|[1-9][0-9]{0,5})\.(0|[1-9][0-9]{0,5})\.(0|[1-9][0-9]{0,5})$ ]]; }
if (( $# > 1 )) || { [[ -n "${1:-}" ]] && ! valid_tag "$1"; }; then
	echo "usage: $0 [vMAJOR.MINOR.PATCH]" >&2
	exit 1
fi

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$HERE/../../.." && pwd)"
UPSTREAM="https://github.com/tailscale/tailscale.git"

TAG="${1:-}"
if [ -z "$TAG" ]; then
	echo "==> Resolving latest Tailscale stable release"
	TAG="$(git ls-remote --tags --refs "$UPSTREAM" \
		| awk '{print $2}' | sed 's|refs/tags/||' \
		| grep -E '^v[0-9]+\.[0-9]+\.[0-9]+$' | sort -V | tail -1)"
	[ -n "$TAG" ] || { echo "!! could not resolve latest release" >&2; exit 1; }
fi
valid_tag "$TAG" || { echo "!! invalid stable release tag" >&2; exit 1; }
echo "==> Building Tailscale $TAG"

SHORT="${TAG#v}"
WORKDIR="$(mktemp -d)"
trap 'rm -rf "$WORKDIR"' EXIT

echo "==> Fetching upstream $TAG"
git clone -q --depth 1 --branch "$TAG" "$UPSTREAM" "$WORKDIR/tailscale"

echo "==> Applying Android port"
"$HERE/port-android.sh" "$WORKDIR/tailscale"

cd "$WORKDIR/tailscale"

eval "$(./build_dist.sh shellvars)"
echo "==> upstream reports: $VERSION_LONG ($VERSION_GIT_HASH)"

BUILD_TAGS="$(GOOS= GOARCH= go run ./cmd/featuretags \
	--remove 'aws,bird,tap,kube,completion,completion_scripts,wakeonlan,capture,systray,syspolicy,appconnectors,identityfederation,usermetrics,logtail,netlog,linuxdnsfight,tpm' \
	--add 'cli')"

LDFLAGS="-X tailscale.com/version.longStamp=${VERSION_LONG} \
-X tailscale.com/version.shortStamp=${VERSION_SHORT} \
-X tailscale.com/version.gitCommitStamp=${VERSION_GIT_HASH} \
-w -s"

mkdir -p "$REPO_ROOT/dist"

export CGO_ENABLED=0 GOOS=android GOARCH=arm64
go test -c -trimpath -tags="$BUILD_TAGS" -o "$WORKDIR/bridge.test" ./feature/tailnova
go build -trimpath \
	-tags="$BUILD_TAGS" -ldflags="$LDFLAGS" -o "$WORKDIR/tailscaled" ./cmd/tailscaled
grep -aEq 'TailNova-ABI-1([^0-9]|$)' "$WORKDIR/tailscaled" || exit 1
grep -aFq '/main/feeds/android-core-update.json' "$WORKDIR/tailscaled" || exit 1
grep -aFq '/releases/download/core/' "$WORKDIR/tailscaled" || exit 1
grep -aFq 'tailscale.com/drive/driveimpl.(*FileSystemForLocal).HandleConn' "$WORKDIR/tailscaled" || exit 1
grep -aFq 'tailscale.com/feature/tailnova.networkDocument' "$WORKDIR/tailscaled" || exit 1
if grep -aFq 'tailscale.com/feature/tailnova.(*service).taildrive' "$WORKDIR/tailscaled"; then
	echo "!! Obsolete TailNova file browser is still embedded" >&2
	exit 1
fi
if grep -aEq 'TN[0-9]+ health' "$WORKDIR/tailscaled" ||
   grep -aFq -e 'tailscale.com/feature/tailnova.inspectHealth' -e 'tailscale.com/feature/tailnova.(*healthCache).' "$WORKDIR/tailscaled"; then
	echo "!! Obsolete custom Android health code is still embedded" >&2
	exit 1
fi
file "$WORKDIR/tailscaled" | grep -Eq 'ELF.*aarch64.*linker64' || {
	echo "!! Expected an Android ARM64 executable" >&2
	exit 1
}

cd "$REPO_ROOT/dist"
asset="tailscale_${SHORT}_arm64.tgz"
tar --format=ustar --mode=0755 -czf "$asset" -C "$WORKDIR" tailscaled
sum=$(sha256sum < "$asset")
printf '%s  %s\n' "${sum%% *}" "$asset" > SHA256SUMS
cat > latest.json <<JSON
{
  "version": "${SHORT}",
  "tag": "core",
  "longVersion": "${VERSION_LONG}",
  "gitCommit": "${VERSION_GIT_HASH}",
  "assets": {
    "arm64": "$asset"
  }
}
JSON

# Refresh the packager's standard seed only after building and validating the core.
# Stage on the destination filesystem so packaging never observes a partial file.
seed_dir="$REPO_ROOT/build/seed-bin"
mkdir -p "$seed_dir"
seed_tmp="$(mktemp "$seed_dir/.tailscaled-arm64.XXXXXX")"
trap 'rm -rf "$WORKDIR"; rm -f "$seed_tmp"' EXIT
install -m 0755 "$WORKDIR/tailscaled" "$seed_tmp"
mv -f "$seed_tmp" "$seed_dir/tailscaled-arm64"
echo "Built $asset, SHA256SUMS and latest.json; refreshed $seed_dir/tailscaled-arm64"
