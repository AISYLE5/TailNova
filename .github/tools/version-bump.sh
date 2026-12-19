#!/bin/bash
# Bump the module version.
#
# Two digits each for major, minor, reserved (00), and patch.
set -euo pipefail

BUMP_TYPE="${1:-patch}"

case "$BUMP_TYPE" in
  major | minor | patch) ;;
  *)
    echo "Usage: $0 [major|minor|patch]" >&2
    exit 1
    ;;
esac

CURRENT=$(grep '^version=' android/module/module.prop | cut -d'=' -f2 | tr -d 'v')
IFS='.' read -r MAJOR MINOR PATCH _ <<< "$CURRENT"
MAJOR=${MAJOR:-0}
MINOR=${MINOR:-0}
PATCH=${PATCH:-0}

case "$BUMP_TYPE" in
  major) MAJOR=$((MAJOR + 1)); MINOR=0; PATCH=0 ;;
  minor) MINOR=$((MINOR + 1)); PATCH=0 ;;
  patch) PATCH=$((PATCH + 1)) ;;
esac

NEW_VERSION="v${MAJOR}.${MINOR}.${PATCH}"
if (( MAJOR > 99 || MINOR > 99 || PATCH > 99 )); then
  echo "Version exceeds the eight-digit module code format" >&2
  exit 1
fi
NEW_VERSION_CODE=$(printf "%02d%02d00%02d" "$MAJOR" "$MINOR" "$PATCH")
PREVIOUS_CODE=$(sed -n 's/^versionCode=//p' android/module/module.prop)
if (( 10#$NEW_VERSION_CODE <= 10#$PREVIOUS_CODE )); then
  echo "Version code must increase" >&2
  exit 1
fi

sed -i "s/^version=.*/version=$NEW_VERSION/" android/module/module.prop
sed -i "s/^versionCode=.*/versionCode=$NEW_VERSION_CODE/" android/module/module.prop

# The release workflow updates the public feed only after uploading assets.
echo "Bumped $BUMP_TYPE: v$CURRENT -> $NEW_VERSION (code: $NEW_VERSION_CODE)"
