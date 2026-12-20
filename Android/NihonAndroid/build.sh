#!/usr/bin/env bash
set -euo pipefail

if [ -z "${ANDROID_HOME:-}" ]; then
    echo "ANDROID_HOME is not set"
    exit 1
fi

NDK_PATH="${ANDROID_NDK_HOME:-$(ls -d "$ANDROID_HOME"/ndk/* 2>/dev/null | sort -V | tail -n 1)}"
if [ -z "$NDK_PATH" ] || [ ! -f "$NDK_PATH/ndk-build" ]; then
    echo "NDK not found under $ANDROID_HOME/ndk"
    exit 1
fi

mkdir -p build
"$NDK_PATH/ndk-build" \
  NDK_PROJECT_PATH=. \
  APP_BUILD_SCRIPT=Android.mk \
  NDK_APPLICATION_MK=Application.mk \
  NDK_OUT="$PWD/build" \
  NDK_LIBS_OUT="$PWD/libs" \
  -j"$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)"

echo "Build complete: $PWD/libs/arm64-v8a/libnihon.so"
