#!/bin/sh
# Fixture tests for the release helpers shared by the installer and module build.
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"
. android/module/tailscale/scripts/release.sh

fail() {
    echo "FAIL: $*" >&2
    exit 1
}

expect_version() {
    feed_text=$1 expected=$2 repo=$3
    actual=$(printf '%s' "$feed_text" | feed_version "$repo") || fail "rejected valid feed for $repo"
    [ "$actual" = "$expected" ] || fail "expected $expected, got $actual"
}

expect_invalid() {
    feed_text=$1 repo=$2 reason=$3
    if printf '%s' "$feed_text" | feed_version "$repo" >/dev/null 2>&1; then
        fail "accepted invalid feed: $reason"
    fi
}

feed='{"repo":"owner/project","version":"1.2.3","tag":"v1.2.3-android","assets":{"arm64":"tailscale_1.2.3_arm64.tgz"}}'
expect_version "$feed" 1.2.3 Owner/Project
expect_invalid "$feed" Another/Project "repository mismatch"
expect_invalid "$(printf '%s' "$feed" | sed 's/_arm64/_arm/')" owner/project "asset name mismatch"
expect_invalid "$(printf '%s' "$feed" | sed 's/"version"/"status":"unpublished","version"/')" owner/project "unpublished feed"
expect_invalid "$(printf '%s' "$feed" | sed 's/v1.2.3-android/v1.2.4-android/')" owner/project "tag mismatch"
expect_invalid "$(printf '%s' "$feed" | sed 's/"version":"1.2.3"/"version":"1.2.3","version":"1.2.3"/')" owner/project "duplicate field"
expect_invalid "$(printf '%s' "$feed" | sed 's/"version":"1.2.3"/"version":"1.2"/')" owner/project "version format"

work=$(mktemp -d "${TMPDIR:-/tmp}/tailnova-module.XXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM

(
    cd "$work" || exit 1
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
    verified_asset https://fixture asset output || fail "rejected valid asset"
    cmp -s source output || fail "downloaded asset differs"

    for manifest in "" "$sum  different" "bad  asset" "$sum  asset
$sum  asset"; do
        if verified_asset https://fixture asset output; then
            fail "accepted invalid manifest: $manifest"
        fi
    done
    manifest="$sum  asset"
    for name in "" ".hidden" "../asset" "a/b" "asset;id"; do
        if verified_asset https://fixture "$name" output; then
            fail "accepted invalid asset name: $name"
        fi
    done

    printf changed > source
    if verified_asset https://fixture asset output; then
        fail "accepted changed asset"
    fi

    sha256sum() { return 1; }
    if verified_asset https://fixture asset output; then
        fail "accepted failed checksum command"
    fi
)

echo "PASS module"
