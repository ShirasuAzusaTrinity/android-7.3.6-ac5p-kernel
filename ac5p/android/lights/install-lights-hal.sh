#!/system/bin/sh
# Install the AC5P AIDL lights HAL (single panel) and rewrite its init rc.
# Usage: install-lights.sh [install|restore|status]
set -u

TAG=ac5p-lights-20261213
BACKUP=/sdroot/ac5p/backup-$TAG
BIN_SRC=/data/local/tmp/android.hardware.lights-service.ac5p
BIN_DST=/vendor/bin/hw/android.hardware.lights-service.ac5p
RC=/vendor/etc/init/lights-default.rc
STUB=/vendor/bin/hw/android.hardware.lights-service.example
NODE=/sys/class/backlight/ae94000.dsi.0/brightness
SVC=vendor.light-default

remount_rw() {
    mount -o remount,rw / 2>/dev/null || true
    grep ' / ' /proc/mounts | grep -q ' rw,' || { echo "FAIL: / still ro"; exit 1; }
}
remount_ro() {
    sync
    mount -o remount,ro / 2>/dev/null || true
}

backup() {
    mkdir -p "$BACKUP"
    [ -f "$BACKUP/lights-default.rc" ] || cp -a "$RC" "$BACKUP/lights-default.rc"
    [ -f "$BACKUP/android.hardware.lights-service.example" ] || cp -a "$STUB" "$BACKUP/android.hardware.lights-service.example"
    cp -a "$RC" "$BACKUP/lights-default.rc.current"
    ls -l "$BACKUP"
}

case "${1:-install}" in
install)
    [ -f "$BIN_SRC" ] || { echo "FAIL: $BIN_SRC missing"; exit 1; }
    remount_rw
    backup
    # Atomic swap: a second run would otherwise hit "Text file busy" because the
    # HAL may still hold the old inode.
    cp "$BIN_SRC" "$BIN_DST.new" || { echo "FAIL: copy"; exit 1; }
    chmod 0755 "$BIN_DST.new"
    chown root:shell "$BIN_DST.new" 2>/dev/null || true
    mv -f "$BIN_DST.new" "$BIN_DST" || { echo "FAIL: rename"; exit 1; }
    chmod 0755 "$BIN_DST"
    chown root:shell "$BIN_DST" 2>/dev/null || true
    restorecon "$BIN_DST" 2>/dev/null || true

    cat > "$RC" <<'EOF'
service vendor.light-default /vendor/bin/hw/android.hardware.lights-service.ac5p
    class hal
    user root
    group root
    shutdown critical
    seclabel u:r:init:s0
EOF
    chmod 0644 "$RC"
    restorecon "$RC" 2>/dev/null || true

    echo "== installed =="
    ls -lZ "$BIN_DST" "$RC"
    sha256sum "$BIN_DST"
    echo "orig_node=$(cat $NODE)"
    setprop ctl.restart "$SVC"
    sleep 2
    echo "svc=$(getprop init.svc.$SVC)"
    remount_ro
    grep ' / ' /proc/mounts
    ;;
restore)
    remount_rw
    # Both binaries were replaced on a machine that was already booted; put the
    # original stub back on both paths so init finds whatever path it cached.
    if [ -f "$BACKUP/android.hardware.lights-service.example" ]; then
        cp -a "$BACKUP/android.hardware.lights-service.example" "$STUB"
        restorecon "$STUB" 2>/dev/null || true
    fi
    if [ -f "$BACKUP/lights-default.rc" ]; then cp -a "$BACKUP/lights-default.rc" "$RC"; fi
    restorecon "$RC" 2>/dev/null || true
    rm -f "$BIN_DST"
    chmod 0644 "$NODE" 2>/dev/null || true
    setprop ctl.restart "$SVC"
    sleep 2
    echo "svc=$(getprop init.svc.$SVC)"
    ls -lZ "$STUB" "$RC" 2>/dev/null
    remount_ro
    grep ' / ' /proc/mounts
    ;;
status)
    echo "svc=$(getprop init.svc.$SVC)"
    echo "node=$(cat $NODE)"
    ls -lZ "$BIN_DST" 2>/dev/null
    cat "$RC"
    dumpsys lights 2>&1 | head -6
    ;;
*)
    echo "usage: $0 [install|restore|status]"; exit 2;;
esac
