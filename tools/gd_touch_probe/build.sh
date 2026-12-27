#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
MODS_DIR="/storage/emulated/0/Android/media/com.geode.launcher/game/geode/mods"

export GEODE_SDK="${GEODE_SDK:-$HOME/geode-dev/sdk}"
export ANDROID_NDK_ROOT="${ANDROID_NDK_ROOT:-$HOME/geode-dev/android-ndk-r29}"
TOOLCHAIN="$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake"

if [ ! -d "$GEODE_SDK" ]; then
    echo "ERROR: GEODE_SDK not found at $GEODE_SDK" >&2
    exit 1
fi
if [ ! -f "$TOOLCHAIN" ]; then
    echo "ERROR: Android NDK toolchain not found at $TOOLCHAIN" >&2
    exit 1
fi

cd "$SCRIPT_DIR"

# Reuse bindings cache from main repo if available to save time & disk space
EXTRA_ARGS=()
if [ -d "$REPO_ROOT/build/_deps/bindings-src" ]; then
    EXTRA_ARGS+=("-DGEODE_BINDINGS_REPO_PATH=$REPO_ROOT/build/_deps/bindings-src")
fi

echo "=== Configuring GD Touch Probe (Android64, Geode 6.2.0) ==="
cmake -B build -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-23 \
    -DANDROID_STL=c++_shared \
    -DGEODE_TARGET_PLATFORM=Android64 \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DGEODE_CODEGEN_CMAKE_ARGS="-DCMAKE_C_COMPILER=${HOST_CC:-/data/data/com.termux/files/usr/bin/clang};-DCMAKE_CXX_COMPILER=${HOST_CXX:-/data/data/com.termux/files/usr/bin/clang++}" \
    "${EXTRA_ARGS[@]}"

echo "=== Building GD Touch Probe ==="
cmake --build build

GEODE_FILE="$(ls -t build/*.geode 2>/dev/null | head -n 1 || true)"
if [ -z "$GEODE_FILE" ]; then
    echo "ERROR: No .geode output found in $SCRIPT_DIR/build" >&2
    exit 1
fi

mkdir -p "$MODS_DIR"
cp -f "$GEODE_FILE" "$MODS_DIR/evga314.gd_touch_probe.geode"
echo "OK: Installed $MODS_DIR/evga314.gd_touch_probe.geode"
