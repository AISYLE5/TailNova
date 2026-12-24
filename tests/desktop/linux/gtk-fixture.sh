#!/usr/bin/env bash
# Usage: bash gtk-fixture.sh FIXTURE_DIR SCALE TEST [ARGS...]
# Used for clipboard, account/UI and optional preview runs. Never use a real bus,
# settings directory or clipboard; each call owns a separate display and session.
set -euo pipefail
[[ $# -ge 3 && -d $1 && ( $2 == 1 || $2 == 2 ) ]] || {
    echo "usage: $0 FIXTURE_DIR {1|2} TEST [ARGS...]" >&2; exit 2;
}
suite=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$suite/../../.." && pwd)
fixture=$(CDPATH= cd -- "$1" && pwd)
scale=$2; shift 2
session=$(mktemp -d "$fixture/gtk-${scale}x.XXXXXX")
mkdir -p "$session/home" "$session/runtime" "$session/cache" "$session/state"
chmod 700 "$session/runtime"
install -Dm0644 "$root/desktop/linux/tailnova.png" "$session/home/.local/share/icons/hicolor/512x512/apps/tailnova.png"
# No activation directories: an unexpected portal, service or account API cannot
# start against the host session. Both standard D-Bus addresses point here.
cat > "$session/session.conf" <<'BUS'
<busconfig>
  <type>session</type><listen>unix:tmpdir=/tmp</listen><auth>EXTERNAL</auth>
  <policy context="default"><allow send_destination="*"/><allow receive_sender="*"/><allow own="*"/></policy>
</busconfig>
BUS
screen=1280x1024x24
[[ $scale == 1 ]] || screen=2560x1600x24
# dbus-run-session supplies DBUS_SESSION_BUS_ADDRESS only to its child. Set the
# system address there, not in the parent shell; never fall through to systemd.
env -u DBUS_SESSION_BUS_ADDRESS -u DBUS_SYSTEM_BUS_ADDRESS -u DBUS_STARTER_ADDRESS -u DBUS_STARTER_BUS_TYPE \
    -u WAYLAND_DISPLAY -u GTK_MODULES -u GTK_PATH -u GIO_EXTRA_MODULES \
    HOME="$session/home" XDG_CONFIG_HOME="$session/home/.config" XDG_DATA_HOME="$session/home/.local/share" \
    XDG_RUNTIME_DIR="$session/runtime" XDG_CACHE_HOME="$session/cache" XDG_STATE_HOME="$session/state" \
    GSETTINGS_BACKEND=memory LC_ALL=C.UTF-8 TN_TEST_DRIVE_HELPER="$suite/workspace-fixture.py" \
    TN_TEST_ISOLATED_GTK=1 G_DEBUG=fatal-criticals GDK_BACKEND=x11 GDK_SCALE="$scale" GTK_A11Y=none GSK_RENDERER=cairo \
    xvfb-run -a -s "-screen 0 $screen" dbus-run-session --config-file="$session/session.conf" -- \
    bash -c 'export DBUS_SYSTEM_BUS_ADDRESS="${DBUS_SESSION_BUS_ADDRESS:?}"; exec "$@"' gtk-fixture "$@"
