#!/usr/bin/env bash
# Assemble a Debian package from an existing build. Called by tools/package.py.
set -euo pipefail
# Package data is public; the mktemp scratch directory itself stays private.
umask 022

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
out_dir=${1:?usage: package.sh OUT_DIR [VERSION]}
version=${2:-$(sed -n 's/^version=//p' "$root/android/module/module.prop" | head -n 1)}
arch=${3:-$(dpkg --print-architecture)}
case $arch in
    amd64) suffix= ;;
    arm64) suffix=-arm64 ;;
    *) echo "unsupported Debian architecture: $arch" >&2; exit 1 ;;
esac
binary="$root/build/linux${suffix}/TailNova"
test -x "$binary" || { echo "missing $binary; run desktop/linux/build.sh --arch $arch first" >&2; exit 1; }
for tool in dpkg-deb dpkg-architecture dpkg-shlibdeps; do
    command -v "$tool" >/dev/null || { echo "$tool is required (install dpkg-dev)" >&2; exit 1; }
done
seed=$(python3 "$root/tools/desktop/core.py" linux "$arch")
core_version=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["version"])' "$root/feeds/desktop-core.json")
# Build package metadata and executable modes on a native temporary filesystem.
# A checkout/output directory on vboxsf or NTFS cannot represent those modes.
scratch=$(mktemp -d "${TMPDIR:-/tmp}/tailnova-deb.XXXXXXXX")
trap 'rm -rf -- "$scratch"' EXIT
stage="$scratch/debian/tailnova"
mkdir -p -- "$out_dir"
install -d "$stage/DEBIAN" \
    "$stage/usr/bin" \
    "$stage/usr/lib/tailnova" \
    "$stage/usr/share/applications" \
    "$stage/usr/share/icons/hicolor/512x512/apps" \
    "$stage/usr/share/doc/tailnova" \
    "$stage/usr/share/nautilus-python/extensions"
install -d "$stage/usr/lib/tailnova/core" "$stage/usr/lib/systemd/system"
for file in tailscale tailscaled; do
    install -m 0755 "$seed/$file" "$stage/usr/lib/tailnova/core/$file"
done
for file in LICENSE THIRD-PARTY.md seed.json; do
    install -m 0644 "$seed/$file" "$stage/usr/lib/tailnova/core/$file"
done
install -m 0644 "$root/desktop/linux/tailnova-core.service" "$stage/usr/lib/systemd/system/"
install -m 0755 "$(dirname "$binary")/tailnova-backend" "$stage/usr/lib/tailnova/tailnova-backend"
for hook in preinst prerm; do install -m 0755 "$root/desktop/linux/package-prepare" "$stage/DEBIAN/$hook"; done
for hook in postinst postrm; do install -m 0755 "$root/desktop/linux/$hook" "$stage/DEBIAN/$hook"; done
updater=$(python3 "$root/tools/desktop/updater.py" linux "$arch")
install -m 0755 "$updater" "$stage/usr/lib/tailnova/tailnova-update"
install -m 0755 "$binary" "$stage/usr/lib/tailnova/TailNova"
install -m 0644 "$root/desktop/linux/taildrive.py" "$stage/usr/lib/tailnova/taildrive.py"
install -m 0755 "$root/desktop/linux/tailnova" "$stage/usr/bin/tailnova"
install -m 0644 "$root/desktop/linux/org.aisyle.TailNova.desktop" \
    "$stage/usr/share/applications/org.aisyle.TailNova.desktop"
install -m 0644 "$root/desktop/linux/tailnova.png" \
    "$stage/usr/share/icons/hicolor/512x512/apps/tailnova.png"
install -m 0644 "$root/desktop/linux/nautilus-taildrop.py" \
    "$stage/usr/share/nautilus-python/extensions/tailnova-nautilus.py"
install -m 0644 "$root/LICENSE" "$stage/usr/share/doc/tailnova/copyright"
# Keep RelWithDebInfo in build/ for diagnostics; only release copies are
# stripped. Use the target toolchain even during cross packaging.
triplet=$(dpkg-architecture -a"$arch" -qDEB_HOST_GNU_TYPE)
strip_tool=$(command -v "$triplet-strip") || { echo "install binutils-$triplet" >&2; exit 1; }
"$strip_tool" --strip-debug "$stage/usr/lib/tailnova/TailNova" "$stage/usr/lib/tailnova/tailnova-backend"
# Compute the versioned runtime dependencies from the actual ELF, not from the
# minimum source build target (GTK/GIO/libstdc++ ABIs differ by distribution).
cat > "$scratch/debian/control" <<'BUILD_CONTROL'
Source: tailnova
Section: net
Priority: optional
Maintainer: AISYLE5 <aisyle5@users.noreply.github.com>

Package: tailnova
Architecture: any
Description: TailNova desktop
BUILD_CONTROL
runtime_deps=$(cd "$scratch" && dpkg-architecture -a"$arch" -c dpkg-shlibdeps -O -edebian/tailnova/usr/lib/tailnova/TailNova)
[[ $runtime_deps == shlibs:Depends=?* ]] || { echo "Missing runtime dependency metadata" >&2; exit 1; }
runtime_deps=${runtime_deps#shlibs:Depends=}
installed_kb=$(du -sk "$stage" | cut -f1)

cat > "$stage/DEBIAN/control" <<CONTROL
Package: tailnova
Version: ${version}+ts${core_version}
Section: net
Priority: optional
Architecture: $arch
Maintainer: AISYLE5 <aisyle5@users.noreply.github.com>
Homepage: https://github.com/AISYLE5/TailNova
Installed-Size: $installed_kb
Depends: python3, python3-gi, gir1.2-gtk-4.0, gir1.2-adw-1, zenity, pkexec | policykit-1, libglib2.0-bin, init-system-helpers, systemd (>= 249), ca-certificates, iproute2, iptables, ${runtime_deps}
Recommends: rclone, fuse3, gnome-shell-extension-appindicator, nautilus, python3-nautilus
Description: Tailscale clipboard and Taildrop companion for Linux desktops
 Shares clipboard text directly over Tailscale with rooted Android devices,
 receives and sends files and folders through Taildrop, and can run in the
 background from the desktop session. Includes its own Tailscale daemon and CLI.
CONTROL

# Refuse mislabeled packages, including a GUI, updater or seed from another architecture.
python3 - "$stage/usr/lib/tailnova" "$arch" <<'VERIFY_ELF'
from pathlib import Path
import sys
base=Path(sys.argv[1]); machine={"amd64":62,"arm64":183}[sys.argv[2]]
for path in ("TailNova","tailnova-backend","tailnova-update","core/tailscale","core/tailscaled"):
    with (base/path).open("rb") as f: header=f.read(20)
    if header[:6]!=b"\x7fELF\x02\x01" or int.from_bytes(header[18:20],"little")!=machine:
        raise SystemExit("Wrong binary architecture for "+path)
VERIFY_ELF
# GNU install/mkdir may create implicit parents with the caller or shared-mount mode.
# Only normalize our temporary package image; never change existing system directories.
chmod 0755 "$stage"
find "$stage/usr" -type d -exec chmod 0755 -- {} +
package="$out_dir/TailNova-${version}-${arch}.deb"
dpkg-deb --root-owner-group --build "$stage" "$package" >/dev/null
python3 "$root/tools/desktop/check_deb_layout.py" "$package"
echo "built $package"
