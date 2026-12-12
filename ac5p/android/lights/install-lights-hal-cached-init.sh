#!/system/bin/sh
# init parsed lights-default.rc at boot, so it still execs the .example path.
# Make both paths the same verified binary; a cold boot then uses the new rc.
set -u
BACKUP=/sdroot/ac5p/backup-ac5p-lights-20261213
NEW=/vendor/bin/hw/android.hardware.lights-service.ac5p
OLD=/vendor/bin/hw/android.hardware.lights-service.example
SVC=vendor.light-default
NODE=/sys/class/backlight/ae94000.dsi.0/brightness

mount -o remount,rw / || exit 1
grep ' / ' /proc/mounts | grep -q ' rw,' || { echo "FAIL: ro"; exit 1; }

mkdir -p "$BACKUP"
[ -f "$BACKUP/android.hardware.lights-service.example" ] || cp -a "$OLD" "$BACKUP/android.hardware.lights-service.example"
[ -f "$BACKUP/lights-default.rc" ] || cp -a /vendor/etc/init/lights-default.rc "$BACKUP/lights-default.rc"

cp "$NEW" "$OLD.new" || exit 1
chmod 0755 "$OLD.new"
chown root:shell "$OLD.new" 2>/dev/null || true
mv -f "$OLD.new" "$OLD" || exit 1
restorecon "$OLD" 2>/dev/null || true
chmod 0755 "$OLD"
ls -lZ "$OLD" "$NEW"
sha256sum "$OLD" "$NEW"

setprop ctl.stop "$SVC"
sleep 2
setprop ctl.start "$SVC"
for i in 1 2 3 4 5; do
  sleep 1
  PID=$(ps -A | grep -i 'lights-service' | grep -v grep | awk '{print $2}')
  [ -n "$PID" ] && break
done
echo "svc=$(getprop init.svc.$SVC) pid=$PID exe=$(readlink /proc/$PID/exe 2>/dev/null)"

/data/local/tmp/lights-client 128
echo "node=$(cat $NODE)"

mount -o remount,ro /
grep ' / ' /proc/mounts
