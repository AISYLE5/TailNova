#!/system/bin/sh

# DEBUG=1
[ -n "${DEBUG:-}" ] && {
	PS4="+ \${0##*/}:\${LINENO}: "
	set -e
	set -u
	set -x
	set
} || true

stage="$(mktemp -d "$TMPDIR/tailnova.XXXXXX")" || abort "Cannot stage module"
unzip -p "$ZIPFILE" tailscale/scripts/release.sh > "$stage/release.sh" || abort "Missing module helpers"
. "$stage/release.sh" || abort "Cannot load module helpers"
ts_language

install_msg() {
	if [ "$TS_ZH" = 1 ]; then ui_print "$2"; else ui_print "$1"; fi
}
install_fail() {
	if [ "$TS_ZH" = 1 ]; then abort "$2"; else abort "$1"; fi
}

# Verify all online dependencies before touching the installed module.
prepare_binaries() {
    local version revision asset size metadata base info
    [ -s "$stage/tn-guard" ] && [ -s "$stage/tn-verify" ] || return 1
    chmod 0755 "$stage/tn-verify" || return 1
    if [ ! -s "$stage/tailscaled" ]; then
        ts_fetch "https://raw.githubusercontent.com/$TS_BIN_REPO/main/feeds/android-core-update.json" 30 65536 > "$stage/feed.json" || return 1
        metadata="$("$stage/tn-verify" metadata "$stage/feed.json")" || return 1
        set -- $metadata
        [ "$#" = 4 ] || return 1
        version="$1"; revision="$2"; asset="$3"; size="$4"
        [ "$asset" = "tailscale_${version}_abi1_r${revision}_arm64.tgz" ] || return 1
        base="https://github.com/$TS_BIN_REPO/releases/download/core"
        ts_fetch "$base/$asset" 300 "$size" > "$stage/bin.tgz" || return 1
        "$stage/tn-verify" extract "$stage/feed.json" "$stage/bin.tgz" "$stage/tailscaled" || return 1
    fi
    chmod 0755 "$stage/tailscaled" || return 1
    info="$("$stage/tailscaled" --tailnova-info)" || return 1
    [ -z "${version:-}" ] || [ "$info" = "TailNova-ABI-1 $version $revision" ] || return 1
    printf '%s\n' "$info" | grep -Eq '^TailNova-ABI-1 [0-9]+\.[0-9]+\.[0-9]+ [1-9][0-9]{0,5}$'
}

# Only fixed package-owned directories are moved, never user data or queues.
# The journal and backups live on the destination filesystem; an interrupted
# installer can recover the previous generation on the next invocation.
restore_install() {
    [ -d "$txn" ] || return 0
    if [ -e "$txn/committed" ]; then retire_install; return; fi
    if [ -e "$txn/prepared" ] && [ ! -e "$txn/restored" ]; then
      if [ -e "$txn/moving" ]; then
        # A reboot or interrupted attempt must not race a still-running process.
        if [ -x "$TS_BIN_DIR/tn-guard" ]; then
            "$TS_BIN_DIR/tn-guard" service shutdown 7>&- 8>&- 9>&- || return 1
        fi
        for part in app bin clipboard run; do
            if [ -e "$txn/old/$part" ]; then
                rm -rf -- "$TS_DIR/$part" || return 1
                mv -- "$txn/old/$part" "$TS_DIR/$part" || return 1
            elif [ ! -e "$txn/had-$part" ]; then
                rm -rf -- "$TS_DIR/$part" || return 1
            fi
        done
      fi
        sync
        : > "$txn/restored" || return 1
        sync
    fi
    if [ -e "$txn/restored" ]; then
        if [ -e "$txn/resume" ] && [ -x "$TS_BIN_DIR/tn-guard" ]; then
            mkdir -p "$TS_DIR/run" || return 1
            printf 'running\n' > "$TS_DIR/run/daemon.wanted" || return 1
            "$TS_BIN_DIR/tn-guard" service start 7>&- 8>&- 9>&- || return 1
        fi
    fi
    rm -rf -- "$txn"
}
retire_install() {
    if [ -e "$txn/had-bin" ] && [ -d "$txn/old" ]; then
        mkdir -p "$TS_DIR/backups" || return 1
        backup="$(mktemp -d "$TS_DIR/backups/install.XXXXXX")" || return 1
        mv -- "$txn/old" "$backup/previous" || return 1
    fi
    rm -rf -- "$txn"
}
install_cleanup() {
    status=$?
    trap - EXIT HUP INT TERM
    # Recovery must be able to acquire the current updater inode itself.
    exec 7>&- 8>&-
    if [ "$status" != 0 ] && [ -n "${txn:-}" ] && ! restore_install; then
        ui_print "! Automatic rollback needs a retry; previous files retained in $txn"
    fi
    rm -rf -- "$stage"
    exit "$status"
}

# shellcheck disable=SC2034
SKIPUNZIP=1
# shellcheck disable=SC2034
SKIPMOUNT=false

if [ "$BOOTMODE" != true ]; then
	install_msg "! Please install in Magisk Manager or KernelSU Manager" "! 请在 Magisk 或 KernelSU 管理器中安装"
	install_msg "! Install from recovery is NOT supported" "! 不支持在恢复模式下安装"
	abort "-----------------------------------------------------------"
elif [ "$KSU" = true ] && [ "$KSU_VER_CODE" -lt 10670 ]; then
	install_fail "error: Please update your KernelSU and KernelSU Manager" "错误：请更新 KernelSU 及其管理器"
fi

TS_BIN_REPO="AISYLE5/TailNova"

TS_DIR="/data/adb/tailscale"
TS_BIN_DIR="$TS_DIR/bin"

[ "$ARCH" = arm64 ] || install_fail "Only arm64 is supported" "仅支持 arm64"
unzip -qqjo "$ZIPFILE" "tailscale/bin/*-$ARCH" -d "$stage" || install_fail "Missing binaries" "缺少组件"
for f in "$stage"/*-"$ARCH"; do
	mv "$f" "${f%-$ARCH}" || install_fail "Cannot stage binaries" "准备组件失败"
done
prepare_binaries || install_fail "Could not verify binaries. Use the full ZIP." "无法验证组件，请使用完整包。"

# Extract and validate every required component before service shutdown.
mkdir -p "$stage/new/app" "$stage/new/bin" "$stage/new/clipboard" "$stage/new/run" || install_fail "Cannot stage package" "无法准备安装包"
for name in tailscaled tn-guard; do
    mv "$stage/$name" "$stage/new/bin/$name" || install_fail "Cannot stage $name" "组件准备失败"
done
unzip -p "$ZIPFILE" 'tailscale/clipboard/bridge.dex' > "$stage/new/clipboard/bridge.dex" || install_fail "Missing clipboard engine" "缺少剪贴板组件"
unzip -p "$ZIPFILE" 'app/TailNova.apk' > "$stage/new/app/TailNova.apk" || install_fail "Missing APK" "缺少 APK"
[ -s "$stage/new/clipboard/bridge.dex" ] && [ -s "$stage/new/app/TailNova.apk" ] || install_fail "Empty package component" "安装组件为空"
# APK and DEX must have their expected file magic; the build validates their contents.
[ "$(od -An -tx1 -N4 "$stage/new/clipboard/bridge.dex" | tr -d ' \n')" = 6465780a ] || install_fail "Invalid clipboard DEX" "剪贴板组件无效"
[ "$(od -An -tx1 -N4 "$stage/new/app/TailNova.apk" | tr -d ' \n')" = 504b0304 ] || install_fail "Invalid APK" "APK 无效"
ln -sf tailscaled "$stage/new/bin/tailscale" || install_fail "Cannot link CLI" "无法创建命令入口"

# MODPATH is the module manager's private candidate directory. Validate it
# before changing the running private service.
install_msg "- Extracting files..." "- 正在解压文件…"
unzip -qqo "$ZIPFILE" module.prop service.sh uninstall.sh LICENSE -d "$MODPATH" || install_fail "Cannot extract module" "解压模块失败"
if [ "$TS_ZH" = 1 ]; then
    sed -i 's/^description=.*/description=tailscaled 已停止/' "$MODPATH/module.prop"
fi
mkdir -p "$MODPATH/system/bin/" || install_fail "Cannot create links directory" "无法建立命令目录"
for cmd in tailscaled tailscale tn-guard; do
    ln -sf "$TS_BIN_DIR/$cmd" "$MODPATH/system/bin/$cmd" || install_fail "Cannot link $cmd" "无法建立命令链接"
done
for cmd in tailscaled.service tailscaled.update; do
    ln -sf "$TS_BIN_DIR/tn-guard" "$MODPATH/system/bin/$cmd" || install_fail "Cannot link $cmd" "无法建立命令链接"
done
set_perm_recursive "$MODPATH/system/bin/" 0 0 0755 0755 "u:object_r:system_file:s0"
set_perm "$MODPATH/service.sh" 0 0 0755 "u:object_r:system_file:s0"
set_perm "$MODPATH/uninstall.sh" 0 0 0755 "u:object_r:system_file:s0"
[ -s "$MODPATH/service.sh" ] && [ -x "$MODPATH/service.sh" ] && [ -x "$MODPATH/uninstall.sh" ] || install_fail "Invalid module scripts" "模块脚本无效"

# Stage on the target filesystem first and recover a previous interrupted install.
mkdir -p "$TS_DIR" || install_fail "Cannot create private directory" "无法创建私有目录"
txn="$TS_DIR/.install-transaction"
command -v flock >/dev/null 2>&1 || install_fail "Module manager must supply flock" "模块管理器缺少 flock"
exec 9> "$TS_DIR/.install.lock" || install_fail "Cannot open installation lock" "无法打开安装锁"
flock -n 9 || install_fail "Another installation is running" "已有安装任务运行"
restore_install || install_fail "Previous install recovery failed" "上次安装恢复失败"
mkdir -m 0700 "$txn" || install_fail "Installation busy" "安装事务忙"
trap install_cleanup EXIT
trap 'exit 1' HUP INT TERM
mkdir -p "$txn/old" "$txn/new" || install_fail "Cannot stage transaction" "无法准备事务"
for part in app bin clipboard run; do
    mv -- "$stage/new/$part" "$txn/new/$part" || install_fail "Cannot stage component" "组件准备失败"
    if [ -e "$TS_DIR/$part" ]; then : > "$txn/had-$part" || install_fail "Cannot record transaction" "无法记录事务"; fi
done
# TMPDIR may be tmpfs: BusyBox mv across filesystems need not retain labels.
# Normalize on the destination filesystem before writing the prepared marker.
set_perm_recursive "$txn/new/bin" 0 0 0755 0755 "u:object_r:system_file:s0" || install_fail "Cannot label staged binaries" "无法设置组件权限"
set_perm "$txn/new/clipboard" 0 0 0700 || install_fail "Cannot label clipboard directory" "无法设置剪贴板权限"
set_perm "$txn/new/clipboard/bridge.dex" 0 0 0400 || install_fail "Cannot label clipboard engine" "无法设置剪贴板权限"
set_perm "$txn/new/app/TailNova.apk" 0 0 0644 || install_fail "Cannot label APK" "无法设置 APK 权限"
set_perm "$txn/new/run" 0 0 0700 || install_fail "Cannot label runtime" "无法设置运行目录权限"
if [ -x "$TS_BIN_DIR/tn-guard" ]; then
    if [ ! -s "$TS_DIR/run/daemon.wanted" ] || grep -qx running "$TS_DIR/run/daemon.wanted"; then : > "$txn/resume"; else printf 'stopped\n' > "$txn/new/run/daemon.wanted"; fi
fi
: > "$txn/prepared" || install_fail "Cannot prepare transaction" "无法准备事务"
sync
if [ -x "$TS_BIN_DIR/tn-guard" ]; then
    install_msg "- Stopping installed service" "- 正在停止已安装的服务"
    "$TS_BIN_DIR/tn-guard" service shutdown 9>&- || install_fail "Service busy, retry later" "服务忙，请稍后重试"
fi
# Protect both inode generations of the existing updater lock while run/ is replaced.
if [ -d "$TS_DIR/run" ]; then
    exec 8> "$TS_DIR/run/update.lock" || install_fail "Cannot open update lock" "无法打开更新锁"
    flock -n 8 || install_fail "Core update is running" "核心更新正在运行"
fi
exec 7> "$txn/new/run/update.lock" || install_fail "Cannot stage update lock" "无法准备更新锁"
flock -n 7 || install_fail "Cannot acquire staged update lock" "无法锁定更新事务"
: > "$txn/moving" || install_fail "Cannot record install phase" "无法记录安装事务"
sync
for part in app bin clipboard run; do
    if [ -e "$txn/had-$part" ]; then mv -- "$TS_DIR/$part" "$txn/old/$part" || install_fail "Backup failed" "备份失败"; fi
    mv -- "$txn/new/$part" "$TS_DIR/$part" || install_fail "Install failed" "安装失败"
done
sync
: > "$txn/committed" || install_fail "Cannot commit installation" "无法提交安装"
sync
retire_install || install_msg "! Installation complete; previous-file cleanup deferred." "! 安装完成，旧文件清理将延后。"
trap - EXIT HUP INT TERM
exec 7>&- 8>&- 9>&-
rm -rf -- "$stage"

install_msg "- Installing the TailNova app..." "- 正在安装 TailNova…"
# Keep the APK available for manual installation if PackageManager is busy.
APP_APK="$TS_DIR/app/TailNova.apk"
mkdir -p "$TS_DIR/app" || install_fail "Cannot create app directory" "创建应用目录失败"
unzip -qqjo "$ZIPFILE" 'app/TailNova.apk' -d "$TS_DIR/app" || install_fail "Missing APK" "缺少 APK"
set_perm "$APP_APK" 0 0 0644
if pm install -r -g "$APP_APK" >/dev/null 2>&1; then
	install_msg "  TailNova installed." "  已安装 TailNova。"
else
	install_msg "! Install TailNova manually after reboot." "! 请重启后手动安装 TailNova。"
	ui_print "    pm install -r $APP_APK"
fi
ui_print ""
install_msg "  AFTER REBOOT: open TailNova and grant it root permission --" "  重启后请打开 TailNova 并授予 Root 权限。"
install_msg "  KernelSU Manager -> Superuser -> TailNova -> allow." "  KernelSU 管理器 → 超级用户 → TailNova → 允许。"
install_msg "  Without it TailNova cannot reach the daemon and will say so." "  未授权时 TailNova 无法连接守护进程。"

install_msg "- Starting service in background." "- 正在后台启动服务。"
( . "$MODPATH/service.sh" )
install_msg "- Before reboot, use /data/adb/tailscale/bin/tailscale." "- 重启前可使用 /data/adb/tailscale/bin/tailscale。"
[ -n "${DEBUG:-}" ] && { set +ue; } || true
