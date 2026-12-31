#!/usr/bin/env bash
# Linux desktop suite: native protocol, GTK, mock Taildrive and dummy user-systemd.
set -euo pipefail
suite=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$suite/../../.." && pwd)
build="$root/build/linux-tests"
# A stale negative-case flag must not change the default fixture.
unset TN_TEST_SETUP_ONLY TN_TEST_UNAVAILABLE TN_TEST_DENY_FILE TN_TEST_CAPABILITY TN_TEST_EMPTY_SHARES TN_TEST_NATIVE_PICKER

usage() { echo "usage: $0 [--no-build]"; }
case "${1:-}" in
    '') bash "$root/desktop/linux/build.sh" --tests;;
    --no-build) [[ $# == 1 ]] || { usage >&2; exit 2; };;
    --help|-h) usage; exit 0;;
    *) usage >&2; exit 2;;
esac

version=$(sed -n 's/^version=//p' "$root/android/module/module.prop")
[[ $("$build/TailNova" --version) == "TailNova $version" ]] || { echo "TailNova CLI version does not match module.prop" >&2; exit 1; }
echo 'PASS Linux application version'

fixture=$(mktemp -d "${TMPDIR:-/tmp}/tailnova-linux-tests.XXXXXX")
cleanup() {
    local rc=$?
    if (( rc != 0 )) || [[ ${TAILNOVA_KEEP_FIXTURE:-0} == 1 ]]; then
        printf 'Linux test fixture retained: %s\n' "$fixture" >&2
    else
        rm -rf -- "$fixture"
    fi
}
trap cleanup EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM
run() {
    local label=$1; shift
    printf '\n== %s ==\n' "$label"
    if "$@"; then return; else
        local rc=$?
        printf 'FAIL %s (exit %s)\n' "$label" "$rc" >&2
        exit "$rc"
    fi
}

run 'Shared desktop data' python3 "$suite/../common/fixture.py" create "$fixture"
run 'Native unit tests' "$build/native-tests" "$fixture"
run 'GUI upgrade singleton handoff' dbus-run-session -- "$build/native-tests" --gui-upgrade-handoff
run 'Shared transfer protocol' "$build/desktop-transfer"
run 'Linux integration' stdbuf -oL -eL "$build/native-integration" "$fixture"
run 'Independent ZIP verification' python3 "$suite/../common/fixture.py" verify "$fixture"
run 'GTK clipboard' bash "$suite/gtk-fixture.sh" "$fixture" 1 "$build/clipboard-test" \
    "$fixture/image.png" "$fixture/test & 文本.txt" "$fixture/测试目录/中文.txt"
ui=("$suite/gtk-fixture.sh" "$fixture")
account="$build/account-ui-test"
run 'GTK workspace' bash "${ui[@]}" 1 "$account"
run 'GTK native folder picker' env TN_TEST_NATIVE_PICKER=1 GIO_USE_VFS=local GIO_USE_VOLUME_MONITOR=unix \
    bash "${ui[@]}" 1 "$account" --sharing-native-picker
for mode in TN_TEST_CAPABILITY=share TN_TEST_CAPABILITY=access TN_TEST_SETUP_ONLY=1 TN_TEST_UNAVAILABLE=1; do
    run "GTK sharing $mode" env "$mode" bash "${ui[@]}" 1 "$account" --sharing-permissions
done
run 'Shared Taildrive LocalAPI and scoped actions' "$build/drive-test"
echo 'PASS Linux desktop suite'
