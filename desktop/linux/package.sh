#!/usr/bin/env bash
# Assemble a Debian package from an existing build. Called by tools/package.py.
set -euo pipefail

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
out_dir=${1:?usage: package.sh OUT_DIR [VERSION]}
version=${2:-$(sed -n 's/^version=//p' "$root/android/module/module.prop" | head -n 1)}
binary="$root/build/linux/TailNova"
test -x "$binary" || { echo "missing $binary; run desktop/linux/build.sh first" >&2; exit 1; }
command -v dpkg-deb >/dev/null || { echo "dpkg-deb is required to build the Linux package" >&2; exit 1; }

machine=$(uname -m)
case "$machine" in
    x86_64|amd64) arch=amd64 ;;
    aarch64|arm64) arch=arm64 ;;
    *) echo "unsupported Debian architecture: $machine" >&2; exit 1 ;;
esac

stage="$out_dir/TailNova-${version}_${arch}"
install -d "$stage/DEBIAN" \
    "$stage/usr/bin" \
    "$stage/usr/lib/tailnova" \
    "$stage/usr/share/applications" \
    "$stage/usr/share/icons/hicolor/512x512/apps" \
    "$stage/usr/share/doc/tailnova" \
    "$stage/usr/share/nautilus-python/extensions"
install -m 0755 "$binary" "$stage/usr/lib/tailnova/TailNova"
ln -s /usr/lib/tailnova/TailNova "$stage/usr/bin/tailnova"
install -m 0644 "$root/desktop/linux/org.aisyle.TailNova.desktop" \
    "$stage/usr/share/applications/org.aisyle.TailNova.desktop"
install -m 0644 "$root/desktop/linux/tailnova.png" \
    "$stage/usr/share/icons/hicolor/512x512/apps/tailnova.png"
install -m 0644 "$root/desktop/linux/nautilus-taildrop.py" \
    "$stage/usr/share/nautilus-python/extensions/tailnova-nautilus.py"
install -m 0644 "$root/desktop/linux/README.md" "$stage/usr/share/doc/tailnova/README.md"
install -m 0644 "$root/LICENSE" "$stage/usr/share/doc/tailnova/copyright"
installed_kb=$(du -sk "$stage" | cut -f1)

cat > "$stage/DEBIAN/control" <<CONTROL
Package: tailnova
Version: $version
Section: net
Priority: optional
Architecture: $arch
Maintainer: AISYLE5 <aisyle5@users.noreply.github.com>
Homepage: https://github.com/AISYLE5/TailNova
Installed-Size: $installed_kb
Depends: libc6, libstdc++6, libgcc-s1, libgtk-4-1, libadwaita-1-0, libglib2.0-0t64 | libglib2.0-0, zlib1g
Recommends: tailscale, gnome-shell-extension-appindicator, nautilus, python3-nautilus
Description: Tailscale clipboard and Taildrop companion for Linux desktops
 Shares clipboard text directly over Tailscale with rooted Android devices,
 receives and sends files and folders through Taildrop, and can run in the
 background from the desktop session. Requires the official Tailscale client.
CONTROL

package="$out_dir/TailNova-${version}.deb"
dpkg-deb --root-owner-group --build "$stage" "$package" >/dev/null
echo "built $package"
