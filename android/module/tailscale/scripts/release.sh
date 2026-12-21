#!/system/bin/sh
# Shared by the installer and the running module. No insecure fallback.
ts_language() {
	_ts_locale="$(getprop persist.sys.locale 2>/dev/null || true)"
	[ -n "$_ts_locale" ] || _ts_locale="$(getprop ro.product.locale 2>/dev/null || true)"
	TS_ZH=0
	case "$(printf '%s' "${_ts_locale%%,*}" | tr '[:upper:]_' '[:lower:]-')" in
		zh|zh-hans|zh-hans-*|zh-cn|zh-cn-*|zh-sg|zh-sg-*|zh-my|zh-my-*) TS_ZH=1 ;;
	esac
}

ts_fetch() {
	curl -q --proto '=https' --proto-redir '=https' --max-time "${2:-30}" -fsSL "$1"
}

verified_asset() {
	local base name dest sums expected actual
	base="$1"
	name="$2"
	dest="$3"
	case "$name" in ''|.*|*[!a-zA-Z0-9_.-]*) return 1 ;; esac
	ASSET_ERROR=download-failed
	sums="$(ts_fetch "$base/SHA256SUMS" 60)" || return 1
	ASSET_ERROR=checksum-failed
	expected="$(printf '%s\n' "$sums" | awk -v n="$name" 'NF==2 && $2==n {print $1}')" || return 1
	[ "${#expected}" = 64 ] || return 1
	case "$expected" in *[!0-9a-f]*) return 1 ;; esac
	ASSET_ERROR=download-failed
	ts_fetch "$base/$name" 300 > "$dest" || return 1
	[ -s "$dest" ] || return 1
	ASSET_ERROR=checksum-failed
	if command -v sha256sum >/dev/null 2>&1; then
		actual="$(sha256sum < "$dest")" || return 1
	else
		actual="$(busybox sha256sum < "$dest")" || return 1
	fi
	[ "${actual%% *}" = "$expected" ] || return 1
	ASSET_ERROR=""
}

# Compare up to four numeric components, ignoring the daemon build suffix.
version_is_newer() {
	local a b left right i value
	left=${1%%[-+]*}
	right=${2%%[-+]*}
	for value in "$left" "$right"; do
		case "$value" in ''|.*|*.|*..*|*[!0-9.]*) return 1 ;; esac
	done
	for i in 1 2 3 4; do
		a=${left%%.*}
		b=${right%%.*}
		[ "$a" -gt "$b" ] && return 0
		[ "$a" -lt "$b" ] && return 1
		case "$left" in *.*) left=${left#*.} ;; *) left=0 ;; esac
		case "$right" in *.*) right=${right#*.} ;; *) right=0 ;; esac
	done
	return 1
}
