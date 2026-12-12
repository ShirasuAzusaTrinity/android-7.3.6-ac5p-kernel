#!/system/bin/sh
set -eu
policy=/vendor/etc/audio_policy_configuration.xml
backup=/sdroot/ac5p/backup-audio-20261212/hal-route-20261213/audio-policy.xml
candidate=/data/local/tmp/ac5p-audio-policy-with-volume.xml
replace_policy() {
    cp "$1" "$policy.ac5p-new"
    chmod 0644 "$policy.ac5p-new"
    mv -f "$policy.ac5p-new" "$policy"
    restorecon "$policy" || true
    setprop ctl.restart vendor.audio-hal
    sleep 5
}
if [ "${1:-}" = restore ]; then
    replace_policy "$backup"
    exit
fi
if [ ! -f "$backup" ]; then cp -p "$policy" "$backup"; fi
committed=0
trap 'if [ "$committed" -eq 0 ]; then replace_policy "$backup"; fi' EXIT
replace_policy "$candidate"
test "$(getprop init.svc.vendor.audio-hal)" = running
dumpsys media.audio_policy > /data/local/tmp/ac5p-policy-with-volume.txt
grep -A18 -- '-AUDIO_STREAM_MUSIC (id:' /data/local/tmp/ac5p-policy-with-volume.txt | grep -F -- '-5800'
committed=1
