#!/system/bin/sh
# Restart only system_server so LightsService re-reads the installed HAL.
mount -o remount,rw / >/dev/null 2>&1
mount -o remount,ro / >/dev/null 2>&1
PID=$(pidof system_server)
echo "old_system_server=$PID"
[ -n "$PID" ] && kill -9 "$PID"
for i in $(seq 1 60); do
  sleep 2
  NEW=$(pidof system_server)
  BOOT=$(getprop sys.boot_completed)
  echo "t=$i pid=$NEW boot=$BOOT"
  [ -n "$NEW" ] && [ "$BOOT" = "1" ] && break
done
