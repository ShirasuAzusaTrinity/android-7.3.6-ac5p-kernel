#!/usr/bin/env bash
# Build the small lights test client (reads getLights, sets one level).
# Same external trees as build.sh; see the note there about libbinder_ndk.so.
set -eu

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
ndk=${ANDROID_NDK_HOME:-/opt/android-sdk/ndk/29.0.14206865}
clang="$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android33-clang++"
aidl=${AC5P_LIGHTS_AIDL:-/root/ac5p-lights}
binder=${AC5P_AIDL_BINDER:-/root/ac5p-binder-aosp13/libs/binder/ndk}
platform_lib=${AC5P_PLATFORM_LIB:-/root/ac5p-hal/devlibs/libbinder_ndk.so}
output=${1:-"$source_dir/../build/lights-client"}

mkdir -p "$(dirname -- "$output")"
"$clang" -std=c++17 -O2 -fPIE -pie -static-libstdc++ \
    -I"$aidl/ndk-h" \
    -I"$binder/include_cpp" \
    -I"$binder/include_ndk" \
    -I"$binder/include_platform" \
    "$source_dir/client.cpp" \
    "$aidl/ndk-src/android/hardware/light/ILights.cpp" \
    "$aidl/ndk-src/android/hardware/light/HwLight.cpp" \
    "$aidl/ndk-src/android/hardware/light/HwLightState.cpp" \
    "$aidl/ndk-src/android/hardware/light/BrightnessMode.cpp" \
    "$aidl/ndk-src/android/hardware/light/FlashMode.cpp" \
    "$aidl/ndk-src/android/hardware/light/LightType.cpp" \
    "$platform_lib" \
    -llog -o "$output"

file "$output"
readelf -d "$output" | grep -E 'NEEDED|RUNPATH' || true
sha256sum "$output"
