#!/system/bin/sh
# Install the real AC5P thermal HAL over the mock service.
# Usage: install-thermal-hal.sh [install|restore|status]
set -u

TAG=ac5p-thermal-20261213
BACKUP=/sdroot/ac5p/backup-$TAG
SRC=/data/local/tmp/thermal-service-ac5p
DST=/vendor/bin/hw/android.hardware.thermal@2.0-service.mock
SVC=vendor.thermal-hal-2-0-mock
ORIG=android.hardware.thermal@2.0-service.mock

remount_rw() {
    mount -o remount,rw / 2>/dev/null || true
    grep ' / ' /proc/mounts | grep -q ' rw,' || { echo "FAIL: / still ro"; exit 1; }
}

# A silent failure here leaves the SD card writable for the rest of the session,
# and the overlay only stays writable while some process maps a deleted inode.
remount_ro() {
    sync
    mount -o remount,ro / 2>/dev/null || true
    if grep ' / ' /proc/mounts | grep -q ' rw,'; then
        echo "WARN: / is still rw; a process is probably holding a deleted inode"
    else
        echo "/ is ro"
    fi
}

service_pid() {
    ps -A 2>/dev/null | grep 'thermal@2.0-service.mock' | grep -v grep | awk '{print $2}'
}

# init respawns a `class hal` service as soon as it dies, so `ctl.stop` alone
# can lose the race. Kill whatever is still there; if init simply will not let
# go, say so instead of pretending the loop succeeded.
stop_service() {
    setprop ctl.stop "$SVC"
    for _ in 1 2 3 4 5; do
        sleep 1
        pid=$(service_pid)
        [ -z "$pid" ] && { echo "stopped"; return 0; }
        kill -9 "$pid" 2>/dev/null
    done
    echo "note: init keeps respawning $SVC, verifying the executable after start"
}

# After `mv -f`, a process that started in between keeps the unlinked inode, so
# `readlink /proc/<pid>/exe` ends in " (deleted)". Kill it once more so the
# respawn execs the file that is now on disk.
start_service() {
    pid=
    for _ in 1 2 3 4 5; do
        setprop ctl.start "$SVC" 2>/dev/null
        sleep 1
        pid=$(service_pid)
        [ -n "$pid" ] && break
    done
    [ -n "$pid" ] && sleep 1
    exe=$(readlink "/proc/$pid/exe" 2>/dev/null)
    case "$exe" in
        *"(deleted)"*)
            kill -9 "$pid" 2>/dev/null
            sleep 2
            pid=$(service_pid)
            exe=$(readlink "/proc/$pid/exe" 2>/dev/null)
            ;;
    esac
    echo "svc=$(getprop init.svc.$SVC) pid=${pid:--} exe=${exe:-?}"
}

# A running binary cannot be overwritten in place ("Text file busy"), and `mv`
# resets the mode to 0666, so always swap and re-apply ownership afterwards.
swap_in() {
    cp "$1" "$DST.new" || { echo "FAIL: copy"; return 1; }
    chmod 0755 "$DST.new"
    chown root:shell "$DST.new" 2>/dev/null || true
    mv -f "$DST.new" "$DST" || { echo "FAIL: rename"; return 1; }
    chmod 0755 "$DST"
    chown root:shell "$DST" 2>/dev/null || true
    restorecon "$DST" 2>/dev/null || true
    ls -lZ "$DST"
    sha256sum "$DST"
}

case "${1:-install}" in
install)
    [ -f "$SRC" ] || { echo "FAIL: $SRC missing"; exit 1; }
    remount_rw
    mkdir -p "$BACKUP"
    [ -f "$BACKUP/$ORIG" ] || cp -a "$DST" "$BACKUP/$ORIG"
    stop_service
    swap_in "$SRC" || exit 1
    [ "$(sha256sum "$DST" | cut -d' ' -f1)" = "$(sha256sum "$SRC" | cut -d' ' -f1)" ] || { echo "FAIL: copy mismatch"; exit 1; }
    start_service
    remount_ro
    ;;
restore)
    remount_rw
    [ -f "$BACKUP/$ORIG" ] || { echo "FAIL: no backup in $BACKUP"; exit 1; }
    stop_service
    swap_in "$BACKUP/$ORIG" || exit 1
    start_service
    remount_ro
    ;;
status)
    pid=$(service_pid)
    echo "svc=$(getprop init.svc.$SVC) pid=${pid:--} exe=$(readlink /proc/$pid/exe 2>/dev/null)"
    ls -lZ "$DST" 2>/dev/null
    sha256sum "$DST" 2>/dev/null
    lshal 2>/dev/null | grep -i thermal
    dumpsys thermalservice 2>&1 | sed -n '/Cached temperatures/,/^$/p' | head -6
    grep ' / ' /proc/mounts
    ;;
*) echo "usage: $0 [install|restore|status]"; exit 2;;
esac
