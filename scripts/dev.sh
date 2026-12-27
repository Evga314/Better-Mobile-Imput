#!/system/bin/sh
set -e

DIR="${BMI_DIR:-$HOME/better-mobile-input}"
LEGACY_DIR="${BMI_LEGACY_DIR:-$HOME/better-mobile-input-legacy}"
MODS_DIR="/storage/emulated/0/Android/media/com.geode.launcher/game/geode/mods"
export GEODE_SDK="${GEODE_SDK:-$HOME/geode-dev/sdk}"
NDK_DIR="${ANDROID_NDK_ROOT:-$HOME/geode-dev/android-ndk-r29}"

cd "$DIR"

read_cache_val() {
    cache="$LEGACY_DIR/build/CMakeCache.txt"
    key="$1"
    if [ -f "$cache" ]; then
        grep -m1 "^${key}:" "$cache" 2>/dev/null | cut -d= -f2-
    fi
}

do_configure() {
    TOOLCHAIN=$(read_cache_val "CMAKE_TOOLCHAIN_FILE")
    [ -n "$TOOLCHAIN" ] || TOOLCHAIN="$NDK_DIR/build/cmake/android.toolchain.cmake"

    ABI=$(read_cache_val "ANDROID_ABI")
    [ -n "$ABI" ] || ABI="arm64-v8a"

    PLATFORM=$(read_cache_val "ANDROID_PLATFORM")
    [ -n "$PLATFORM" ] || PLATFORM="android-23"

    STL=$(read_cache_val "ANDROID_STL")
    [ -n "$STL" ] || STL="c++_shared"

    if [ ! -f "$TOOLCHAIN" ]; then
        echo "ERROR: Android NDK toolchain not found at $TOOLCHAIN"
        exit 1
    fi

    echo "=== Configuring CMake (Geode $(cat "$GEODE_SDK/VERSION"), $ABI, $PLATFORM) ==="
    cmake -B build -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
        -DANDROID_ABI="$ABI" \
        -DANDROID_PLATFORM="$PLATFORM" \
        -DANDROID_STL="$STL" \
        -DGEODE_CODEGEN_CMAKE_ARGS="-DCMAKE_C_COMPILER=${HOST_CC:-/data/data/com.termux/files/usr/bin/clang};-DCMAKE_CXX_COMPILER=${HOST_CXX:-/data/data/com.termux/files/usr/bin/clang++}" \
        -DCMAKE_BUILD_TYPE=RelWithDebInfo
}

do_build() {
    if [ -f java/evga314/bmi/BmiTouchBridge.java ] && [ ! -f src/platform/android/touch_bridge_dex.hpp ]; then
        sh scripts/build_dex.sh
    fi
    if [ ! -f build/build.ninja ]; then
        do_configure
    fi
    VER=$(python3 -c 'import json; print(json.load(open("mod.json"))["version"])')
    echo "=== Building Better Mobile Input $VER ==="
    cmake --build build
}

do_install() {
    do_build
    OUT=$(ls -t build/*.geode 2>/dev/null | head -n 1)
    if [ -z "$OUT" ] || [ ! -f "$OUT" ]; then
        echo "ERROR: No .geode artifact found in build/"
        exit 1
    fi
    if [ ! -d "$MODS_DIR" ]; then
        echo "ERROR: Geode mods dir not found: $MODS_DIR"
        exit 1
    fi
    cp -f "$OUT" "$MODS_DIR/evga314.better_mobile_input.geode"
    ls -lh "$MODS_DIR/evga314.better_mobile_input.geode"
    echo "OK: Installed to Geode mods. Restart GD to apply."
}

do_apply() {
    PATCH="$1"
    if [ -z "$PATCH" ]; then
        PATCH=$(ls -t /storage/emulated/0/Download/*.patch /storage/emulated/0/Download/*.patch.txt 2>/dev/null | head -n 1)
    fi
    if [ -z "$PATCH" ] || [ ! -f "$PATCH" ]; then
        echo "ERROR: Patch file not found. Pass path explicitly: ./scripts/dev.sh apply <file.patch>"
        exit 1
    fi
    echo "=== Checking patch: $PATCH ==="
    git apply --check "$PATCH"
    git apply "$PATCH"
    chmod +x scripts/*.sh 2>/dev/null || true
    echo "OK: Patch applied cleanly"

    if grep -q "java/evga314/bmi/BmiTouchBridge.java" "$PATCH"; then
        echo "=== Java bridge changed -> rebuilding DEX ==="
        sh scripts/build_dex.sh
    fi
    do_install
}

do_bump() {
    python3 - <<'PY'
import json, re, pathlib
p = pathlib.Path("mod.json")
mj = json.loads(p.read_text(encoding="utf-8"))
v = mj["version"]
m = re.match(r'^(.*?)(\d+)$', v)
mj["version"] = f"{m.group(1)}{int(m.group(2)) + 1}" if m else v + ".1"
p.write_text(json.dumps(mj, indent=4) + "\n", encoding="utf-8")
print("Bumped version ->", mj["version"])
PY
}

case "${1:-install}" in
    configure) rm -rf build && do_configure ;;
    build)     do_build ;;
    install)   do_install ;;
    dex)       sh scripts/build_dex.sh ;;
    apply)     do_apply "$2" ;;
    pack)      sh scripts/pack_ctx.sh "$2" ;;
    bump)      do_bump ;;
    status)
        echo "SDK: $(cat "$GEODE_SDK/VERSION" 2>/dev/null || echo unknown)"
        git status -sb
        ls -lh "$MODS_DIR/evga314.better_mobile_input.geode" 2>/dev/null || true
        ;;
    *)
        echo "Usage: ./scripts/dev.sh [configure|build|install|apply [patch]|dex|pack|bump|status]"
        exit 1
        ;;
esac
