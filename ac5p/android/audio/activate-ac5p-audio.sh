#!/system/bin/sh
set -eu
hw=/vendor/lib64/hw
factory=$hw/android.hardware.audio@7.0-impl.ranchu.so
primary=$hw/audio.primary.ac5p.so
backup=/sdroot/ac5p/backup-audio-20261212/hal-route-20261213
boot_route=/vendor/bin/ac5p-audio-route.sh
restart_audio() {
    setprop ctl.restart vendor.audio-hal
    sleep 7
    getprop init.svc.vendor.audio-hal
    test "$(getprop init.svc.vendor.audio-hal)" = running
}
replace() {
    cp "$1" "$2.ac5p-new"
    chmod "$3" "$2.ac5p-new"
    mv -f "$2.ac5p-new" "$2"
}
restore() {
    replace "$backup/factory.so" "$factory" 0644
    replace "$backup/primary.so" "$primary" 0644
    replace "$backup/boot-route.sh" "$boot_route" 0755
    restorecon "$factory" "$primary" "$boot_route" || true
    restart_audio
}
if [ "${1:-}" = restore ]; then
    restore
    exit
fi
if [ ! -d "$backup" ]; then
    mkdir "$backup"
    cp -p "$factory" "$backup/factory.so"
    cp -p "$primary" "$backup/primary.so"
    cp -p "$boot_route" "$backup/boot-route.sh"
fi
committed=0
trap 'if [ "$committed" -eq 0 ]; then restore; fi' EXIT
replace "$hw/android.hardware.audio.legacy@7.0-impl.ranchu.so" "$factory" 0644
replace /data/local/tmp/audio.primary.ac5p.route.so "$primary" 0644
replace /data/local/tmp/ac5p-audio-route.sh "$boot_route" 0755
restorecon "$factory" "$primary" "$boot_route" || true
restart_audio
/system/bin/sh "$boot_route"
pid=$(pidof android.hardware.audio.service)
cat "/proc/$pid/maps" > /data/local/tmp/ac5p-audio-maps-20261213.txt
if ! grep -F /vendor/lib64/hw/audio.primary.ac5p.so /data/local/tmp/ac5p-audio-maps-20261213.txt; then
    sha256sum "$factory" "$primary"
    grep -E 'audio.*\.so' /data/local/tmp/ac5p-audio-maps-20261213.txt | awk '{print $NF}' | sort -u
    exit 1
fi
committed=1
