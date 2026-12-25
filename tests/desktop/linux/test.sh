#!/usr/bin/env bash
# Linux desktop suite: native protocol, GTK, mock Taildrive and dummy user-systemd.
set -euo pipefail
suite=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$suite/../../.." && pwd)
build="$root/build/linux-tests"
# Explicit preview and negative-case flags belong to separate runs. A stale
# exported flag must not change the default suite or write an external preview.
unset TN_TEST_WORKSPACE_PREVIEW TN_TEST_SETUP_ONLY TN_TEST_UNAVAILABLE TN_TEST_REFLOW \
      TN_TEST_FOLDERS_PREVIEW TN_TEST_DENY_FILE TN_TEST_CAPABILITY TN_TEST_EMPTY_SHARES TN_TEST_CHINESE TN_TEST_ADD_FORM_PREVIEW TN_TEST_NATIVE_PICKER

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
run_step() {
    local optional=$1 label=$2; shift 2
    printf '\n== %s ==\n' "$label"
    local rc=0
    "$@" || rc=$?
    if (( rc == 77 && optional )); then
        printf 'SKIP %s (prerequisite unavailable)\n' "$label"
    elif (( rc != 0 )); then
        printf 'FAIL %s (exit %s)\n' "$label" "$rc" >&2
        exit "$rc"
    fi
}
run() { run_step 0 "$@"; }
run_optional() { run_step 1 "$@"; }

run 'Shared desktop data' python3 "$suite/../common/fixture.py" create "$fixture"
run 'Native unit tests' "$build/native-tests" "$fixture"
run 'Shared transfer protocol' "$build/desktop-transfer"
run 'Linux integration' stdbuf -oL -eL "$build/native-integration" "$fixture"
run 'Independent ZIP verification' python3 "$suite/../common/fixture.py" verify "$fixture"
run 'GTK clipboard' bash "$suite/gtk-fixture.sh" "$fixture" 1 "$build/clipboard-test" \
    "$fixture/image.png" "$fixture/test & 文本.txt" "$fixture/测试目录/中文.txt"
run 'GTK account, sharing, palette and lifecycle' bash "$suite/gtk-fixture.sh" "$fixture" 1 "$build/account-ui-test"
run 'GTK native folder picker' env TN_TEST_NATIVE_PICKER=1 GIO_USE_VFS=local GIO_USE_VOLUME_MONITOR=unix bash "$suite/gtk-fixture.sh" "$fixture" 1 "$build/account-ui-test" --sharing-native-picker
run 'GTK HiDPI resize' bash "$suite/gtk-fixture.sh" "$fixture" 2 "$build/account-ui-test" --resize-only
run 'GTK sharing: publication-only' env TN_TEST_CAPABILITY=share bash "$suite/gtk-fixture.sh" "$fixture" 1 "$build/account-ui-test" --sharing-permissions
run 'GTK sharing: access-only' env TN_TEST_CAPABILITY=access bash "$suite/gtk-fixture.sh" "$fixture" 1 "$build/account-ui-test" --sharing-permissions
run 'Mock Taildrive policy and LocalAPI' python3 "$suite/taildrive.py"
run_optional 'Taildrive workspace pipe' python3 "$suite/drive-workspace.py"
run 'Debian package layout' python3 "$suite/deb-layout.py"
echo 'PASS Linux desktop suite (including explicitly reported skips)'
