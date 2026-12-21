#!/bin/sh
# Fixture tests for the release helpers shared by the installer and module build.
set -eu

scripts="$PWD/android/module/tailscale/scripts"
mkdir -p build
work=$(mktemp -d build/module-test.XXXXXX)
cd "$work"
. "$scripts/release.sh"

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
    verified_asset https://fixture asset output || fail "rejected valid asset"
    cmp source output || fail "downloaded asset differs"

    for manifest in "" "$sum  different" "bad  asset" "$sum  asset
$sum  asset"; do
        if verified_asset https://fixture asset output; then
            fail "accepted invalid manifest: $manifest"
        fi
    done

    manifest="$sum  asset"
    printf changed > source
    if verified_asset https://fixture asset output; then
        fail "accepted changed asset"
    fi

    sha256sum() { return 1; }
    if verified_asset https://fixture asset output; then
        fail "accepted failed checksum command"
    fi
)

echo "Mandatory release checks: PASS"
