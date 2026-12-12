#!/system/bin/sh
# Install the real AC5P thermal HAL over the mock service.
# Usage: install-thermal-hal.sh [install|restore|status]
set -u

TAG=ac5p-thermal-20261213
BACKUP=/sdroot/ac5p/backup-$TAG
SRC=/data/local/tmp/thermal-service-ac5p
DST=/vendor/bin/hw/android.hardware.thermal@2.0-service.mock
SVC=vendor.thermal-hal-2-0-mock

remount_rw() {
    mount -o remount,rw / 2>/dev/null || true
    grep ' / ' /proc/mounts | grep -q ' rw,' || { echo "FAIL: / still ro"; exit 1; }
}
remount_ro() { sync; mount -o remount,ro / 2>/dev/null || true; }

case "${1:-install}" in
install)
    [ -f "$SRC" ] || { echo "FAIL: $SRC missing"; exit 1; }
    remount_rw
    mkdir -p "$BACKUP"
    [ -f "$BACKUP/android.hardware.thermal@2.0-service.mock" ] || cp -a "$DST" "$BACKUP/android.hardware.thermal@2.0-service.mock"
    setprop ctl.stop "$SVC"
    sleep 1
    cp "$SRC" "$DST.new" || { echo "FAIL: copy"; exit 1; }
    chmod 0755 "$DST.new"
    chown root:shell "$DST.new" 2>/dev/null || true
    mv -f "$DST.new" "$DST" || { echo "FAIL: rename"; exit 1; }
    chmod 0755 "$DST"
    chown root:shell "$DST" 2>/dev/null || true
    [ "$(sha256sum "$DST" | cut -d' ' -f1)" = "$(sha256sum "$SRC" | cut -d' ' -f1)" ] || { echo "FAIL: copy mismatch"; exit 1; }
    chmod 0755 "$DST"
    chown root:shell "$DST" 2>/dev/null || true
    restorecon "$DST" 2>/dev/null || true
    echo "== installed =="
    ls -lZ "$DST"
    sha256sum "$DST"
    PID=$(ps -A 2>/dev/null | grep 'thermal@2.0-service.mock' | grep -v grep | awk '{print $2}')
    [ -n "$PID" ] && kill -9 "$PID"
    for i in 1 2 3 4 5; do
        setprop ctl.start "$SVC" 2>/dev/null
        sleep 1
        PID=$(ps -A 2>/dev/null | grep 'thermal@2.0-service.mock' | grep -v grep | awk '{print $2}')
        [ -n "$PID" ] && break
    done
    sleep 2
    echo "svc=$(getprop init.svc.$SVC) pid=$PID"
    remount_ro
    grep ' / ' /proc/mounts
    ;;
restore)
    remount_rw
    if [ -f "$BACKUP/android.hardware.thermal@2.0-service.mock" ]; then
        cp -a "$BACKUP/android.hardware.thermal@2.0-service.mock" "$DST"
        restorecon "$DST" 2>/dev/null || true
    fi
    setprop ctl.restart "$SVC"
    sleep 3
    echo "svc=$(getprop init.svc.$SVC)"
    remount_ro
    grep ' / ' /proc/mounts
    ;;
status)
    echo "svc=$(getprop init.svc.$SVC)"
    ls -lZ "$DST" 2>/dev/null
    sha256sum "$DST" 2>/dev/null
    dumpsys thermalservice 2>&1 | head -20
    ;;
*) echo "usage: $0 [install|restore|status]"; exit 2;;
esac
