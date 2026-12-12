# AC5P backlight (single panel)

The board ships `lights-default.rc` pointing at the AOSP stub
`android.hardware.lights-service.example`, which reports no lights at all.
`dumpsys lights` was therefore empty, `DisplayDeviceConfig` loaded
`mBacklight=null`, and `cmd display set-brightness` changed nothing: the
framework had no `LogicalLight` to write to. Both panels stayed at whatever
value the bootloader left (`255` and `220`).

The HIDL composer on this device (`android.hardware.graphics.composer@2.1-service`)
does not implement `setDisplayBrightness`, so `BacklightAdapter` falls back to
`LightsManager.LIGHT_ID_BACKLIGHT` (`useSurfaceControl=false`). A working
`android.hardware.light.ILights/default` HAL is the only way to control the
panel. A single light (id 0, `BACKLIGHT`) driving the main panel
`/sys/class/backlight/ae94000.dsi.0/brightness` is sufficient; the secondary
DSI panel is intentionally left alone.

## What changed on the device

| Path | Purpose |
| --- | --- |
| `/vendor/bin/hw/android.hardware.lights-service.ac5p` | AIDL `ILights` HAL, reports one BACKLIGHT and writes the panel node |
| `/vendor/bin/hw/android.hardware.lights-service.example` | Replaced with the same binary, because init parsed `lights-default.rc` before the edit and keeps exec'ing the old path |
| `/vendor/etc/init/lights-default.rc` | Points at `android.hardware.lights-service.ac5p`; used from the next cold boot |
| `/vendor/bin/ac5p-backlight-perm.sh` | `chmod 0666` on the panel brightness node |
| `/vendor/etc/init/zz-ac5p-backlight-perm.rc` | Runs the helper on `sys.boot_completed=1` and when the HAL starts |

The HAL runs as `nobody`, but the backlight attribute is `root:root 0644`, so
the node needs an explicit `chmod` after every boot. Doing this from an init
script is preferable to patching the display driver or to changing `ueventd`
rules: no kernel change, and the sysfs attribute itself stays owned by root.

## Verified on kernel #73 (2026-12-13)

```
$ dumpsys lights
Service: aidl (android.hardware.light.ILights$Stub$Proxy@...)
Lights:
  Light id=0 ordinal=0 color=ffcccccc

$ dumpsys display | grep mBacklightAdapter
mBacklightAdapter=BacklightAdapter [useSurfaceControl=false (force_anyway? false),
    backlight=com.android.server.lights.LightsService$LightImpl@...]

$ cmd display set-brightness 0.10   -> /sys/class/backlight/ae94000.dsi.0/brightness = 26
$ cmd display set-brightness 0.30   -> 77
$ cmd display set-brightness 0.50   -> 128
$ cmd display set-brightness 0.80   -> 204
$ cmd display set-brightness 1.00   -> 255
```

`0.1..1.0` maps linearly to `26..255`, which is the framework's own
`brightnessFloatToInt` curve (0.0 is reserved for screen off). The 0.40
default used by this unit gives 103.

## Build

Three trees have to be present on the build host; none of them are part of this
repo:

| Variable | Default | Content |
| --- | --- | --- |
| `ANDROID_NDK_HOME` | `/opt/android-sdk/ndk/29.0.14206865` | NDK r29, for `aarch64-linux-android33-clang++` |
| `AC5P_LIGHTS_AIDL` | `/root/ac5p-lights` | `ndk-h/` and the AIDL-generated `ndk-src/android/hardware/light/*.cpp` |
| `AC5P_AIDL_BINDER` | `/root/ac5p-binder-aosp13/libs/binder/ndk` | `android/binder*.h` headers (`include_cpp`, `include_ndk`, `include_platform`) |
| `AC5P_PLATFORM_LIB` | `/root/ac5p-hal/devlibs/libbinder_ndk.so` | the device's own `libbinder_ndk.so` |

```
bash build.sh [output]          # HAL
bash build-client.sh [output]   # lights-client
```

The platform `libbinder_ndk.so` is required: the one inside NDK r29 is a stub
that only exports `AStatus_getServiceSpecificError`, so linking against it fails
with undefined `AServiceManager_addService`/`getService`. `-static-libstdc++` is
also required, otherwise the binary needs `libc++_shared.so`, which the vendor
partition does not have. The result depends only on `libbinder_ndk.so`,
`libm.so`, `libdl.so` and `libc.so`.

`lights-client` exists because `service call .../ 1` cannot decode the array
returned by `getLights` and always reports `No data available`, which looks like
a broken HAL but is only a `service` tool limitation.

## Reinstall / rollback

Installing from a stock image only needs `install-lights-hal.sh`: it copies the
binary, rewrites `lights-default.rc` and restarts the service. On a device that
was **already booted** when the HAL was first installed, init still holds the rc
it parsed, so `install-lights-hal-cached-init.sh` has to run once as well; it
points the cached `.example` path at the same binary. After the next cold boot
only the `ac5p` path is used and that second script is unnecessary.

```
adb push android.hardware.lights-service.ac5p /data/local/tmp/
adb push install-lights-hal.sh /data/local/tmp/
adb shell sh /data/local/tmp/install-lights-hal.sh install

# only for a device that booted before the HAL existed:
adb push install-lights-hal-cached-init.sh /data/local/tmp/
adb shell sh /data/local/tmp/install-lights-hal-cached-init.sh

adb push ac5p-backlight-perm.sh zz-ac5p-backlight-perm.rc /data/local/tmp/
adb push install-backlight-perm.sh /data/local/tmp/
adb shell sh /data/local/tmp/install-backlight-perm.sh install
adb shell "sh /data/local/tmp/restart-framework.sh"   # or reboot
```

`restart-framework.sh` kills `system_server` so `LightsService` re-reads the
HAL; the framework comes back on its own. The scripts remount the root overlay
read-write and put it back to read-only when they finish.

Both originals are kept in `/sdroot/ac5p/backup-ac5p-lights-20261213/`:

* `android.hardware.lights-service.example` (AOSP stub, 16192 bytes)
* `lights-default.rc`

```
adb shell sh /data/local/tmp/install-lights-hal.sh restore
adb shell sh /data/local/tmp/install-backlight-perm.sh restore
adb shell "sh /data/local/tmp/restart-framework.sh"
```

`restore` puts the stub back on both paths, reinstates the original rc, removes
the `ac5p` binary and the boot helpers, and resets the node to `0644`. The
framework then goes back to `mBacklight=null` and brightness control stops
working, which is the pre-fix state.

## Not verified

* Cold boot. The rc triggers are installed but the only validated path is
  "restart `system_server` after installing the HAL". A reboot still has to be
  observed once to prove `zz-ac5p-backlight-perm.rc` runs early enough.
* Optical brightness at each level; only the sysfs value and the framework
  colour were read back.
* Autobrightness, which needs a working light sensor; the sensor HAL is still
  being sorted out.
* The secondary panel (`ae96000.dsi.0`) is deliberately untouched: the HAL
  reports a single light and never writes that node.
