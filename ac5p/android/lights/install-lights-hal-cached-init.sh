#!/system/bin/sh
# Only needed on a device that was already booted when the HAL was installed.
#
# init parsed the original lights-default.rc at boot, so the running service
# still execs android.hardware.lights-service.example. Point that path at the
# same verified binary so the HAL starts this boot too; the rewritten rc takes
# over from the next cold boot and the original stub is kept in the backup
# directory, so `install-lights-hal.sh restore` puts it back.
#
# Run install-lights-hal.sh first (it creates the ac5p binary and the backup).
set -u
BACKUP=/sdroot/ac5p/backup-ac5p-lights-20261213
NEW=/vendor/bin/hw/android.hardware.lights-service.ac5p
OLD=/vendor/bin/hw/android.hardware.lights-service.example
CLIENT=/data/local/tmp/lights-client
SVC=vendor.light-default
NODE=/sys/class/backlight/ae94000.dsi.0/brightness

[ -f "$NEW" ] || { echo "FAIL: $NEW missing, run install-lights-hal.sh install first"; exit 1; }

mount -o remount,rw / || exit 1
grep ' / ' /proc/mounts | grep -q ' rw,' || { echo "FAIL: ro"; exit 1; }

mkdir -p "$BACKUP"
[ -f "$BACKUP/android.hardware.lights-service.example" ] || cp -a "$OLD" "$BACKUP/android.hardware.lights-service.example"

cp "$NEW" "$OLD.new" || exit 1
chmod 0755 "$OLD.new"
chown root:shell "$OLD.new" 2>/dev/null || true
mv -f "$OLD.new" "$OLD" || exit 1
chmod 0755 "$OLD"
chown root:shell "$OLD" 2>/dev/null || true
restorecon "$OLD" 2>/dev/null || true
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

if [ -x "$CLIENT" ]; then
  "$CLIENT" 128
  echo "node=$(cat "$NODE")"
else
  echo "skip client: $CLIENT not present"
fi

mount -o remount,ro /
grep ' / ' /proc/mounts
