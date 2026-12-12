#!/usr/bin/env bash
set -euo pipefail

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
hal_root=${AC5P_HAL_ROOT:-/root/ac5p-hal}
headers=${AC5P_HIDL_ROOT:-/root/ac5p-sns-hal}
ndk=${ANDROID_NDK_HOME:-/opt/android-sdk/ndk/29.0.14206865}
clang="$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android33-clang++"
output=${1:-"$source_dir/../build/thermal-service-ac5p"}
libs="$hal_root/devlibs"
vndk_libs=${AC5P_VNDK_LIBS:-"$libs"}

# <log/log.h> shim. In the repo it lives next to the audio HAL; in the original
# scratch tree it sits under $source_dir/audio/include.
log_h=${AC5P_LOG_H:-}
if [ -z "$log_h" ]; then
    if [ -f "$source_dir/../audio/include/log/log.h" ]; then
        log_h=$source_dir/../audio/include
    else
        log_h=$source_dir/audio/include
    fi
fi

includes=(-isystem "$hal_root/inc_clean" -isystem "$hal_root/thermal" -isystem "$headers/gen"
          -isystem "$log_h")
for path in libhidl/base/include libhidl/transport/include libbase/include libutils/include \
            libfmq/base libfmq/include libhwbinder/include; do
    includes+=(-isystem "$headers/src/$path")
done

# HIDL's device ABI uses the platform libc++ namespace (std::__1).
"$clang" -std=c++17 -O2 -Wall -Wextra -Werror -DANDROID -fno-rtti -fno-exceptions \
    -nostdinc++ -nostdlib++ -D_LIBCPP_SUPPORT_XLOCALE_POSIX_L_FALLBACK_H \
    -isystem "$headers/libcxx/include" "${includes[@]}" "$source_dir/thermal-service-ac5p.cpp" \
    "$libs/android.hardware.thermal@2.0.so" "$libs/android.hardware.thermal@1.0.so" \
    "$vndk_libs/libhidlbase.so" "$vndk_libs/libutils.so" "$hal_root/insight/libc++.so" -llog -o "$output"
