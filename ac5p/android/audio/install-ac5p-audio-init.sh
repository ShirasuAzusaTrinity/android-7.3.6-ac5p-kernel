#!/system/bin/sh
set -eu
route=/vendor/etc/init/zz-ac5p-audio-route.rc
backup=/sdroot/ac5p/backup-audio-20261212/hal-route-20261213/boot-route.rc
if [ ! -f "$backup" ]; then cp -p "$route" "$backup"; fi
if [ "${1:-}" = restore ]; then source="$backup"; else source=/data/local/tmp/zz-ac5p-audio-route-fixed.rc; fi
cp "$source" "$route.ac5p-new"
chmod 0644 "$route.ac5p-new"
mv -f "$route.ac5p-new" "$route"
restorecon "$route" || true
cat "$route"
