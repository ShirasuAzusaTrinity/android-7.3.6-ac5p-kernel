# AC5P Android 13 audio

The HIDL 7.0 service uses its existing legacy factory to load `audio.primary.ac5p.so`. The HAL opens ALSA card 0/device 2 for the speaker and device 1 for the TX digital microphones. AudioFlinger applies stream volume from the supplied policy.

## Build

On Linux, set `ANDROID_NDK_HOME` to the NDK directory, `AC5P_AUDIO_HEADERS` to the Android platform header tree containing `hardware/audio.h`, `system/audio.h`, their platform dependencies and `tinyalsa/asoundlib.h`, and `AC5P_TINYALSA_LIB` to the matching ARM64 target `libtinyalsa.so`. Run `bash build.sh` to produce `audio.primary.ac5p.route.so`.

## Install on the AC5P GSI overlay

Use the AC5P maintenance ADB root session. This procedure expects the existing Ranchu HIDL services and a writable SD-backed root overlay. It restarts Android audio services. The scripts save the original files under `/sdroot/ac5p/backup-audio-20261212/hal-route-20261213`. Run from this directory after building.

```sh
adb push audio.primary.ac5p.route.so activate-ac5p-audio.sh install-ac5p-volume-policy.sh install-ac5p-audio-init.sh /data/local/tmp/
adb push ../vendor/bin/ac5p-audio-route.sh /data/local/tmp/ac5p-audio-route.sh
adb push ../vendor/etc/audio_policy_configuration.xml /data/local/tmp/ac5p-audio-policy-with-volume.xml
adb push ../vendor/etc/init/zz-ac5p-audio-route.rc /data/local/tmp/zz-ac5p-audio-route-fixed.rc
adb shell mount -o remount,rw /
adb shell sh /data/local/tmp/activate-ac5p-audio.sh
adb shell sh /data/local/tmp/install-ac5p-volume-policy.sh
adb shell sh /data/local/tmp/install-ac5p-audio-init.sh
adb shell mount -o remount,ro /
```

Proceed to each install command after the previous one succeeds. To roll back, remount the overlay writable, run each successfully applied install script with `restore` in reverse order, then remount read-only. Init reads the installed boot rule on the next boot.

## Verification on kernel #72

- AAudio playback opened PCM2. ALSA hardware and application pointers advanced with AW8896 DSP running. PCM and the HAL-owned route closed in standby.
- At media indices 4 and 9, AudioFlinger reported −44 dB and −28 dB for the media stream.
- AAudio capture on PCM1 returned 96,000 frames and 55,102 nonzero samples and closed successfully.
- After the PCM recovery change, NetEase Cloud Music reported playback of `水木清华` while PCM2 advanced. Two isolated PCM write errors occurred during the observed session and PCM2 resumed. Long-session stability, cold boot and acoustic output level remain to be confirmed.
