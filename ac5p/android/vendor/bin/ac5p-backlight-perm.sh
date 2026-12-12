#!/system/bin/sh
# Make the single panel backlight writable by the lights HAL.
N=/sys/class/backlight/ae94000.dsi.0/brightness
[ -e "$N" ] || exit 0
chmod 0666 "$N"
echo "ac5p-backlight-perm: $(ls -l $N)" > /dev/kmsg 2>/dev/null || true
