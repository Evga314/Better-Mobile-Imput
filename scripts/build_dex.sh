#!/system/bin/sh
# Why this script generates src/platform/android/touch_bridge_dex.hpp:
# A Geode mod on Android is a native .so without its own APK, so it cannot package
# Java classes inside GD's APK. This script compiles java/evga314/bmi/BmiTouchBridge.java
# into Android DEX bytecode and embeds it as a C++ byte array loaded at runtime via
# dalvik.system.InMemoryDexClassLoader (Android 8+, zero temp files on disk).

set -e

DIR="${BMI_DIR:-$HOME/better-mobile-input}"
JAVA_SRC="$DIR/java/evga314/bmi/BmiTouchBridge.java"
ANDROID_JAR="${ANDROID_JAR:-$HOME/cts-redirect/libs/android.jar}"
OUT_HPP="$DIR/src/platform/android/touch_bridge_dex.hpp"

if [ ! -f "$JAVA_SRC" ]; then
    echo "INFO: $JAVA_SRC not present yet, skipping DEX build"
    exit 0
fi

if [ ! -f "$ANDROID_JAR" ]; then
    echo "ERROR: android.jar not found at $ANDROID_JAR (set ANDROID_JAR env var)"
    exit 1
fi

TMP_DIR="$DIR/build/dex_tmp"
rm -rf "$TMP_DIR"
mkdir -p "$TMP_DIR/cls" "$TMP_DIR/dex"

javac -source 1.8 -target 1.8 -classpath "$ANDROID_JAR" \
    -d "$TMP_DIR/cls" \
    "$JAVA_SRC"

CLASS_FILES=$(find "$TMP_DIR/cls" -name "*.class")
d8 --min-api 23 --lib "$ANDROID_JAR" --output "$TMP_DIR/dex" $CLASS_FILES

python3 - "$TMP_DIR/dex/classes.dex" "$OUT_HPP" <<'PY'
import sys, pathlib
dex = pathlib.Path(sys.argv[1]).read_bytes()
out = pathlib.Path(sys.argv[2])
out.parent.mkdir(parents=True, exist_ok=True)
lines = [
    "// Auto-generated from java/evga314/bmi/BmiTouchBridge.java via scripts/build_dex.sh",
    "#pragma once",
    "#include <cstddef>",
    "#include <cstdint>",
    "",
    "namespace bmi::platform {",
    f"inline constexpr uint8_t kBmiTouchBridgeDex[{len(dex)}] = {{",
]
for i in range(0, len(dex), 16):
    chunk = ", ".join(f"0x{b:02x}" for b in dex[i:i+16])
    lines.append(f"    {chunk},")
lines.append("};")
lines.append("} // namespace bmi::platform")
out.write_text("\n".join(lines) + "\n", encoding="utf-8")
print(f"OK: Generated {out} ({len(dex)} bytes DEX)")
PY
