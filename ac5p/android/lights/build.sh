#!/usr/bin/env bash
# Build the AC5P AIDL lights HAL (single panel: ae94000.dsi.0).
#
# Needs three external trees, none of which belong in this repo:
#   AC5P_LIGHTS_AIDL  - generated/checked-out AIDL for android.hardware.light
#                       (aidl/, ndk-h/, ndk-src/, all from the platform tree)
#   AC5P_AIDL_BINDER  - platforms/frameworks/native/libs/binder/ndk headers
#   AC5P_PLATFORM_LIB - platform libbinder_ndk.so (see note below)
# All three default to the paths used on the build host.
set -eu

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
ndk=${ANDROID_NDK_HOME:-/opt/android-sdk/ndk/29.0.14206865}
clang="$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android33-clang++"
aidl=${AC5P_LIGHTS_AIDL:-/root/ac5p-lights}
binder=${AC5P_AIDL_BINDER:-/root/ac5p-binder-aosp13/libs/binder/ndk}
# NDK r29 ships a stub libbinder_ndk.so that only exports
# AStatus_getServiceSpecificError. Link the device's own copy instead.
platform_lib=${AC5P_PLATFORM_LIB:-/root/ac5p-hal/devlibs/libbinder_ndk.so}
output=${1:-"$source_dir/../build/android.hardware.lights-service.ac5p"}

mkdir -p "$(dirname -- "$output")"
"$clang" -std=c++17 -O2 -fPIE -pie -static-libstdc++ \
    -I"$aidl/ndk-h" \
    -I"$binder/include_cpp" \
    -I"$binder/include_ndk" \
    -I"$binder/include_platform" \
    "$source_dir/main.cpp" \
    "$aidl/ndk-src/android/hardware/light/ILights.cpp" \
    "$aidl/ndk-src/android/hardware/light/HwLight.cpp" \
    "$aidl/ndk-src/android/hardware/light/HwLightState.cpp" \
    "$aidl/ndk-src/android/hardware/light/BrightnessMode.cpp" \
    "$aidl/ndk-src/android/hardware/light/FlashMode.cpp" \
    "$aidl/ndk-src/android/hardware/light/LightType.cpp" \
    "$platform_lib" \
    -o "$output"

file "$output"
readelf -d "$output" | grep -E 'NEEDED|RUNPATH|RPATH' || true
sha256sum "$output"
