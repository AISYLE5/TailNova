#!/system/bin/sh
# Shared by the installer and the module build.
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

# Read only release identifiers. Construct the download URL from pinned constants.
feed_version() {
	awk -F '"' -v repo="$1" '
	{
		for (i=2; i+2<=NF; i+=2)
			if ($(i+1) ~ /^[[:space:]]*:[[:space:]]*$/) {
				key=$i
				if (++seen[key]>1) exit 1
				f[key]=$(i+2)
			}
	}
	END {
		v=f["version"]
		if (tolower(f["repo"])!=tolower(repo) || f["status"]=="unpublished" ||
		    v !~ /^[0-9]+\.[0-9]+\.[0-9]+(\.[0-9]+)?$/ ||
		    f["tag"]!="v" v "-android" || f["arm64"]!="tailscale_" v "_arm64.tgz") exit 1
		print v
	}'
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
	actual="$(sha256sum < "$dest")" || return 1
	[ "${actual%% *}" = "$expected" ] || return 1
	ASSET_ERROR=""
}
