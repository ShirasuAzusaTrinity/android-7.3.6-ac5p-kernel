# AC5P thermal HAL

The vendor image ships `/vendor/bin/hw/android.hardware.thermal@2.0-service.mock`,
the AOSP mock. Its rc still declares both `android.hardware.thermal@1.0::IThermal`
and `@2.0::IThermal`, so `lshal` looked healthy, but the service itself only
reported the AOSP fixtures (`test temperature sensor`, `test cooling device`).
Every real zone on the board was invisible to `ThermalManager`, to the power HAL
and to `dumpsys thermalservice`.

The board exposes 38 `thermal_zone*` and 3 `cooling_device*` entries under
`/sys/class/thermal`, so the service was replaced with a thin HIDL 2.0
implementation that reads them directly.

## What changed on the device

| Path | Purpose |
| --- | --- |
| `/vendor/bin/hw/android.hardware.thermal@2.0-service.mock` | Real implementation (79816 bytes, `root:shell 0755`, `u:object_r:vendor_file:s0`) |
| `/vendor/etc/init/android.hardware.thermal@2.0-service.rc` | Unchanged: same service name, `class hal`, `user system`, `seclabel u:r:init:s0` |

Only the binary is replaced, so init, SELinux policy and the service name
(`vendor.thermal-hal-2-0-mock`) are untouched. The original mock is kept in
`/sdroot/ac5p/backup-ac5p-thermal-20261213/` (38832 bytes).

## Mapping

Zones are discovered by scanning `/sys/class/thermal/thermal_zone*`; the name in
`type` is both the HIDL `name` and the source of the Android `TemperatureType`:

| Name prefix | Type |
| --- | --- |
| `cpu*`, `cpuss*` | `CPU` |
| `gpu*` | `GPU` |
| `qcom-battmgr-bat`, `bat*` | `BATTERY` |
| `skin*` | `SKIN` |
| `usb*` | `USB_PORT` |
| anything else | `UNKNOWN` |

`camera*`, `aoss*`, `modem*`, `cdsp*`, `mem*`, `video*` therefore stay at
`UNKNOWN` (reported as `-1` by the framework): Android has no type for them and
inventing one would make the numbers harder to interpret, not easier.

Cooling devices map `cpufreq-*` to `CoolingType::CPU` and everything else to
`COMPONENT`. Registering 2.0 also serves 1.0, and `getCoolingDevices` (V1)
deliberately returns an empty list: HIDL 1.0 models fans in RPM, while Linux
cooling devices only have a unitless state.

Thresholds use the kernel trip points: only `critical` has an Android
equivalent (`ThrottlingSeverity::SHUTDOWN`); `passive`/`hot` trips have no
severity mapping, so their slots stay `NaN` instead of being guessed.

## Verified on kernel #73 (2026-12-13)

```
$ lshal | grep thermal
DM       Y android.hardware.thermal@1.0::IThermal/default
DM,FC    Y android.hardware.thermal@2.0::IThermal/default

$ dumpsys thermalservice
Cached temperatures:
    Temperature{mValue=50.4, mType=0,  mName=cpu0-thermal,     mStatus=0}
    Temperature{mValue=43.8, mType=1,  mName=gpuss-1-thermal,  mStatus=0}
    Temperature{mValue=44.0, mType=-1, mName=modem1-thermal,   mStatus=0}
Current cooling devices from HAL:
    CoolingDevice{mValue=0, mType=2, mName=cpufreq-cpu0}
    CoolingDevice{mValue=0, mType=2, mName=cpufreq-cpu3}
    CoolingDevice{mValue=0, mType=2, mName=cpufreq-cpu7}
```

Cross-checked against sysfs in the same session: 38 zones, 3 coolers,
`thermal_zone17 = cpu0-thermal 44000`, `thermal_zone37 = qcom-battmgr-bat 37000`,
`cooling_device0..2 = cpufreq-cpu0/3/7 cur_state=0`. Values track the live
temperatures (they moved by several degrees between reads).

## Build

```
export ANDROID_NDK_HOME=/opt/android-sdk/ndk/29.0.14206865
export AC5P_HAL_ROOT=/root/ac5p-hal          # devlibs, HIDL stubs, libc++
export AC5P_HIDL_ROOT=/root/ac5p-sns-hal     # generated HIDL headers + libcxx
bash build.sh [output]
```

The source is built against the platform libc++ namespace (`-nostdinc++
-nostdlib++`, `std::__1`) because the HIDL ABI on this image is the platform
one, not the NDK one.

## Install / rollback

```
adb push thermal-service-ac5p /data/local/tmp/
adb push install-thermal-hal.sh /data/local/tmp/
adb shell sh /data/local/tmp/install-thermal-hal.sh install
adb shell sh /data/local/tmp/install-thermal-hal.sh status
adb shell sh /data/local/tmp/install-thermal-hal.sh restore
```

The script remounts the SD-backed root overlay read-write, backs up the original
mock, installs through a `.new` + `mv -f` rename (the running binary cannot be
overwritten in place: `Text file busy`), re-applies `0755`/`root:shell`/
`restorecon` after the rename, then restarts the service. Unlike the lights HAL,
the thermal HAL is HIDL and needs no `system_server` restart: the framework
re-reads it as soon as the new process registers.

Both `install` and `restore` are safe to repeat; running `install` twice was
tested and leaves the same hash and the same service state.

One detail matters for the SD-backed overlay: `mount -o remount,ro /` fails with
`EBUSY` while any process still maps an inode that a rename unlinked. Since init
respawns a `class hal` service the moment it dies, an early version of the
script finished with a fresh instance already exec'ing the replaced file, and
the overlay then refused to go read-only for the rest of the session. The script
now kills the running instance until none is left, and after starting it checks
`/proc/<pid>/exe` for the ` (deleted)` suffix, restarting once more if needed.

## Not verified

* Cold boot. The service was only validated by restarting it in the running
  system.
* The `notifyThrottling` callback path. No zone reached its `critical` trip
  during testing, so the change-driven notification was never observed.
* Long-run stability and behaviour under sustained thermal load.
