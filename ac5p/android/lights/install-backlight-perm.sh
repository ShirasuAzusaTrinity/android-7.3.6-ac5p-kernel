#!/system/bin/sh
# Install the boot-time permission helper for the panel backlight node.
# Usage: install-backlight-perm.sh [install|restore|status]
set -u
BACKUP=/sdroot/ac5p/backup-ac5p-lights-20261213
SH_SRC=/data/local/tmp/ac5p-backlight-perm.sh
RC_SRC=/data/local/tmp/zz-ac5p-backlight-perm.rc
SVC=vendor.light-default

case "${1:-install}" in
install)
    [ -f "$SH_SRC" ] || { echo "FAIL: $SH_SRC"; exit 1; }
    [ -f "$RC_SRC" ] || { echo "FAIL: $RC_SRC"; exit 1; }
    mount -o remount,rw / || exit 1
    grep ' / ' /proc/mounts | grep -q ' rw,' || { echo "FAIL: ro"; exit 1; }
    mkdir -p "$BACKUP"
    [ -f "$BACKUP/zz-ac5p-backlight-perm.rc" ] || cp -a /vendor/etc/init/zz-ac5p-backlight-perm.rc "$BACKUP/zz-ac5p-backlight-perm.rc" 2>/dev/null || true
    cp "$SH_SRC" /vendor/bin/ac5p-backlight-perm.sh
    chmod 0755 /vendor/bin/ac5p-backlight-perm.sh
    chown root:shell /vendor/bin/ac5p-backlight-perm.sh 2>/dev/null || true
    restorecon /vendor/bin/ac5p-backlight-perm.sh 2>/dev/null || true
    cp "$RC_SRC" /vendor/etc/init/zz-ac5p-backlight-perm.rc
    chmod 0644 /vendor/etc/init/zz-ac5p-backlight-perm.rc
    restorecon /vendor/etc/init/zz-ac5p-backlight-perm.rc 2>/dev/null || true
    /vendor/bin/ac5p-backlight-perm.sh
    ls -lZ /vendor/bin/ac5p-backlight-perm.sh /vendor/etc/init/zz-ac5p-backlight-perm.rc
    ls -l /sys/class/backlight/ae94000.dsi.0/brightness
    mount -o remount,ro /
    grep ' / ' /proc/mounts
    ;;
restore)
    mount -o remount,rw / || exit 1
    rm -f /vendor/bin/ac5p-backlight-perm.sh /vendor/etc/init/zz-ac5p-backlight-perm.rc
    chmod 0644 /sys/class/backlight/ae94000.dsi.0/brightness
    mount -o remount,ro /
    grep ' / ' /proc/mounts
    ;;
status)
    ls -l /vendor/bin/ac5p-backlight-perm.sh /vendor/etc/init/zz-ac5p-backlight-perm.rc 2>/dev/null
    ls -l /sys/class/backlight/ae94000.dsi.0/brightness
    ;;
*) echo "usage: $0 [install|restore|status]"; exit 2;;
esac
