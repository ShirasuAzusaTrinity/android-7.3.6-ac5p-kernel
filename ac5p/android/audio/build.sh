#!/usr/bin/env bash
set -eu
: "${ANDROID_NDK_HOME:?Set the path to the Android NDK}"
: "${AC5P_AUDIO_HEADERS:?Set the path to the Android platform and TinyALSA headers}"
: "${AC5P_TINYALSA_LIB:?Set the path to the target ARM64 libtinyalsa.so}"
src=$(cd -- "$(dirname -- "$0")" && pwd)
ndk="$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin"
"$ndk/aarch64-linux-android33-clang" -Wall -Wextra -Werror -fPIC -shared \
    -I "$src/include" -idirafter "$AC5P_AUDIO_HEADERS" \
    -Wl,-soname,audio.primary.ac5p.so -Wl,--no-undefined \
    -o "${1:-audio.primary.ac5p.route.so}" \
    "$src/ac5p_audio_primary.c" "$AC5P_TINYALSA_LIB" -llog
