#!/bin/sh
# Build the matching release sources in a fresh directory.
set -eu
root=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
ndk=${ANDROID_NDK_HOME:-/opt/homebrew/share/android-ndk}
set -- "$ndk"/toolchains/llvm/prebuilt/*/bin
tool=$1
[ -x "$tool/armv7a-linux-androideabi21-clang" ] || { echo "Set ANDROID_NDK_HOME to NDK r30" >&2; exit 1; }
src="$root/build/oscam-src"
[ -f "$src/config.h" ] || { echo "Extract the corresponding source archive into build/ first" >&2; exit 1; }
cd "$src"
make -j4 CC="$tool/armv7a-linux-androideabi21-clang" STRIP="$tool/llvm-strip" HOSTCC=clang \
    GIT_SHA=2df23a36 VER=2.26.12-12099 CONF_DIR=/data/adb/oscam/conf \
    LIB_PTHREAD= EXTRA_CFLAGS="-fPIE" EXTRA_LDFLAGS="-pie"
cp Distribution/oscam-2.26.12-12099@2df23a36-armv7a-unknown-linux-android21 "$root/build/oscam"
