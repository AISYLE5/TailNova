#!/usr/bin/env bash
# Build the Android ARM64 daemon and its release metadata.
set -euo pipefail
valid_tag() { [[ "$1" =~ ^v(0|[1-9][0-9]{0,5})\.(0|[1-9][0-9]{0,5})\.(0|[1-9][0-9]{0,5})$ ]]; }
if (( $# > 2 )) || { [[ -n "${1:-}" ]] && ! valid_tag "$1"; }; then
	echo "usage: $0 [vMAJOR.MINOR.PATCH] [REVISION]" >&2
	exit 1
fi

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$HERE/../../.." && pwd)"
TAG="${1:-}"
if [ -z "$TAG" ]; then
	TAG="v$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["version"])' "$REPO_ROOT/desktop/core-lock.json")"
fi
valid_tag "$TAG" || { echo "!! invalid stable release tag" >&2; exit 1; }
echo "==> Building Tailscale $TAG"

SHORT="${TAG#v}"
REVISION="${2:-}"
if [[ -z "$REVISION" ]]; then
    REVISION=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["android"])' "$REPO_ROOT/tools/core-revisions.json")
fi
[[ "$REVISION" =~ ^[1-9][0-9]{0,5}$ ]] || { echo "Invalid packaging revision" >&2; exit 1; }
RELEASE_KEY="${TAILNOVA_RELEASE_PUBLIC_KEY:-}"
[[ -z "$RELEASE_KEY" || "$RELEASE_KEY" =~ ^[0-9a-f]{64}$ ]] || exit 1
if [[ ${TAILNOVA_RELEASE_BUILD:-0} = 1 ]]; then
    (cd "$REPO_ROOT" && python3 -c 'from tools.core_sign import public_key; public_key(required=True)')
fi
WORKDIR="$(mktemp -d)"
trap 'rm -rf "$WORKDIR"' EXIT

echo "==> Fetching checksum-database verified upstream module $TAG"
export GOWORK=off GOFLAGS='' GOTOOLCHAIN=local GOSUMDB=sum.golang.org GOPRIVATE='' GONOSUMDB=''
(cd "$WORKDIR" && go mod download -json "tailscale.com@$TAG") > "$WORKDIR/module.json"
# Build only from the checksum-verified module copy, not a mutable Git tag
# checkout or its executable build scripts. Origin identifies the source commit.
readarray -t verified < <(python3 - "$WORKDIR/module.json" "$TAG" <<'PYMETA'
import json,os,re,subprocess,sys
m=json.load(open(sys.argv[1])); o=m.get('Origin',{})
ref='refs/tags/'+sys.argv[2]
repo='https://github.com/tailscale/tailscale'
if (m.get('Path')!='tailscale.com' or o.get('VCS')!='git' or m.get('Version')!=sys.argv[2] or not re.fullmatch(r'h1:[A-Za-z0-9+/]{43}=',m.get('Sum','')) or
    not re.fullmatch(r'[0-9a-f]{40}',o.get('Hash','')) or o.get('Ref',ref)!=ref or
    o.get('URL',repo).removesuffix('.git')!=repo):
    raise SystemExit('Unverified upstream module provenance')
# Module proxies can omit URL and Ref. Verify against the peeled upstream
# tag, or an independently verified commit pin for an offline build.
pin=os.environ.get('TAILNOVA_UPSTREAM_COMMIT')
if not pin and ('URL' not in o or 'Ref' not in o):
    refs=subprocess.check_output(['git','ls-remote',repo+'.git',ref,ref+'^{}'],text=True)
    tags={name:sha for sha,name in (line.split() for line in refs.splitlines())}
    pin=tags.get(ref+'^{}',tags.get(ref,''))
if pin is not None and pin!=o['Hash']:
    raise SystemExit('Upstream tag does not match module commit')
print(m['Dir']);print(o['Hash']);print(m['Sum'])
PYMETA
)
[[ ${#verified[@]} = 3 ]] || { echo 'Missing verified module metadata' >&2; exit 1; }
cp -R "${verified[0]}" "$WORKDIR/tailscale"
chmod -R u+rwX "$WORKDIR/tailscale"
VERSION_GIT_HASH="${verified[1]}"
VERSION_SHORT="$SHORT"
VERSION_LONG="$SHORT-t${VERSION_GIT_HASH:0:9}"
echo "==> Verified module: ${verified[2]}"

fingerprint=$(python3 "$HERE/seed.py")
echo "==> Applying Android port"
bash "$HERE/port-android.sh" "$WORKDIR/tailscale"

cd "$WORKDIR/tailscale"

echo "==> upstream reports: $VERSION_LONG ($VERSION_GIT_HASH)"

BUILD_TAGS="$(GOOS= GOARCH= go run -mod=readonly ./cmd/featuretags \
	--remove 'aws,bird,tap,kube,completion,completion_scripts,wakeonlan,capture,systray,syspolicy,appconnectors,identityfederation,usermetrics,logtail,netlog,linuxdnsfight,tpm' \
	--add 'cli')"

LDFLAGS="-X tailscale.com/version.longStamp=${VERSION_LONG} \
-X tailscale.com/version.shortStamp=${VERSION_SHORT} \
-X tailscale.com/version.gitCommitStamp=${VERSION_GIT_HASH} \
-X tailscale.com/feature/tailnova.coreRevision=$REVISION \
-X tailscale.com/feature/tailnova.releasePublicKey=$RELEASE_KEY \
-w -s"

mkdir -p "$REPO_ROOT/dist"

export CGO_ENABLED=0 GOOS=android GOARCH=arm64
go test -c -mod=readonly -trimpath -tags="$BUILD_TAGS" -o "$WORKDIR/bridge.test" ./feature/tailnova
go build -mod=readonly -buildvcs=false -trimpath \
	-tags="$BUILD_TAGS" -ldflags="$LDFLAGS" -o "$WORKDIR/tailscaled" ./cmd/tailscaled
grep -aEq 'TailNova-ABI-1([^0-9]|$)' "$WORKDIR/tailscaled" || exit 1
[[ -z "$RELEASE_KEY" ]] || grep -aFq "$RELEASE_KEY" "$WORKDIR/tailscaled" || exit 1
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

cat "$REPO_ROOT/LICENSE" <(printf '\nTailscale core\n\n') LICENSE <(printf '\n') licenses/tailscale.md > "$REPO_ROOT/dist/LICENSE"
python3 "$HERE/seed.py" "$WORKDIR/tailscaled" "$SHORT" "$REVISION" "$fingerprint" > "$WORKDIR/seed.json"
asset="$(python3 "$HERE/artifact.py" "$WORKDIR/tailscaled" "$REPO_ROOT/dist" "$SHORT" "$REVISION" "$VERSION_GIT_HASH")"

# Refresh the packager's standard seed only after building and validating the core.
# Stage on the destination filesystem so packaging never observes a partial file.
seed_dir="$REPO_ROOT/build/seed-bin"
mkdir -p "$seed_dir"
seed_tmp="$(mktemp "$seed_dir/.tailscaled-arm64.XXXXXX")"
trap 'rm -rf "$WORKDIR"; rm -f "$seed_tmp"' EXIT
install -m 0755 "$WORKDIR/tailscaled" "$seed_tmp"
install -m 0644 "$WORKDIR/seed.json" "$seed_dir/tailscaled-arm64.json"
install -m 0644 "$REPO_ROOT/dist/LICENSE" "$seed_dir/tailscaled-arm64.LICENSE"
mv -f "$seed_tmp" "$seed_dir/tailscaled-arm64"
echo "Built $asset, SHA256SUMS and latest.json; refreshed $seed_dir/tailscaled-arm64"
