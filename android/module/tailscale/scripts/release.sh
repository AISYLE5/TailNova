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

# Only package-owned paths and bounded files are accepted by the compiled
# signed-feed verifier. curl itself has a second independent size ceiling.
ts_fetch() {
    curl -q --proto '=https' --proto-redir '=https' --max-time "${2:-30}" --max-filesize "${3:-65536}" -fsSL "$1"
}
