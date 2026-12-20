#!/system/bin/sh
DIR=$(dirname "$(realpath "$0")")
# shellcheck source=../settings.sh
. "$DIR"/../settings.sh
mkdir -p "$TS_RUN_DIR"
# The version is read, not needed. A read that fails must not stop the boot:
# this script is under `set -e`, and an empty version used to be enough to
# abort it -- which meant the daemon, the receiver and the supervisor were
# all never started, with nothing in any log to say so.
module_version=$(busybox awk -F'=' '!/^ *#/ && /version=/ { print $2 }' "$TS_MOD_PROP" 2>/dev/null || true)
[ -n "$module_version" ] || module_version="unknown"
log Info "Tailscaled Reborn version : ${module_version}."

# The scratch directory. Files waiting to be pushed carry copies of
# whatever was shared, so the directory holds them at root alone, and 0700
# for the directory itself so nobody can even list what is in it.
mkdir -p "${TS_DIR}/tmp" 2>/dev/null || true
chmod 0700 "${TS_DIR}/tmp" 2>/dev/null || true

# Bound the logs once at boot.
rotate_log() {
  _path="$1"
  _keep_lines="$2"
  _max_bytes="$3"
  [ -s "$_path" ] || return 0
  _bytes=$(wc -c < "$_path" 2>/dev/null || echo 0)
  case "$_bytes" in
    ''|*[!0-9]*) return 0 ;;
  esac
  [ "$_bytes" -le "$_max_bytes" ] && return 0
  tail -n "$_keep_lines" "$_path" > "$_path.tmp" 2>/dev/null && \
    mv -f "$_path.tmp" "$_path" 2>/dev/null
}
rotate_log "${TS_RUN_DIR}/tailscaled.log" 2000 5242880
rotate_log "${TS_RUN_LOG_FILE}" 2000 2097152

ensure_cli_symlink
ensure_supervisor || { log Error "Cannot start tb-guard"; exit 1; }
