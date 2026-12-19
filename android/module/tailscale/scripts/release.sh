#!/system/bin/sh
# Shared by the installer and the running module. No insecure fallback.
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
