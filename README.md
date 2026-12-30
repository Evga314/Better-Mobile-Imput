# Better Mobile Input (BMI)

**English** | [Русский](README.ru.md)

A Geode mod for **Geometry Dash on Android** that enchance input stability, reduce input-lag, stabilizes frame pacing, and ships with an Android-patched **Click Between Frames** engine plus built-in precision tests.

**Android only. No root required.**

> **Status — Public Beta (`v0.3.0-beta.3`):** Core features are working and benchmarked, but more device testing and polish are still in progress. Bug reports and device feedback are very welcome — open a [GitHub Issue](https://github.com/Evga314/Better-Mobile-Input/issues) and attach the `.txt` report exported from the **Tests** tab!

> **Compatibility:** Incompatible with standalone **Click Between Frames** (`syzzi.click_between_frames`) and **CBF Lite** (`zmx.cbf-lite`), because an Android-patched CBF engine is built in. You can disable CBF at any time in the BMI menu for 100% vanilla physics with no CBF watermark.

---

## Key Features

- **Touch Input:** Unbuffered Touch Dispatch (Android 11+) and an automatic Classic-only `ACTION_MOVE` filter (Android 8+) to cut input latency and queue noise without changing physics.
- **Display & Frame Pacing:** `eglSwapInterval(0)`, arm64 post-swap FPS limiter (touches never stall behind frame sleep), Hardware VSync Anchor via `EGL_ANDROID_get_frame_timestamps` (Android 8+), auto refresh-rate tracking, and optional ADPF CPU hints (Android 13+).
- **Android-Patched CBF (based on syzzi's CBF `v1.5.2`):** adds our `AndroidSimClock` precision fix with nanosecond kernel touch timestamps (Android 14+), calibrated Input Window, Mid-Step Spawn Sync, and optional Custom TPS detection on top of CBF's standard features.
- **Built-in Benchmarks & UI:** Native GD menu (accessible from Pause, Level, and My Level screens) in **EN / RU** with info buttons, interactive 5s Touch Sensor Probe, Virtual Kernel Wave Test (Level ID `154686609`, Test List ID `2822551`), and one-tap report export (Clipboard / Android file picker / Share Sheet).

---

## Benchmark Results

Tested on **ASUS ROG Phone 9** (Android 16, 185 Hz / 185 FPS, stock SurfaceFlinger, no root tweaks) in level `154686609` (mini-wave, 4x speed, Free Mode, 240 TPS) using kernel `uinput/evdev` touch injection (`37.3 / 37.3 ms`, 108 cycles / 216 edges) and an independent read-only probe ([`tools/gd_touch_probe`](tools/gd_touch_probe)):

| Metric | Vanilla CBS (GD 2.2091) | Stock CBF (syzzi) | BMI + Patched CBF |
| :--- | :---: | :---: | :---: |
| Click Timing Error (`avg / p95 / max`) | `1.11 / 3.96 / 6.46 ms` | `0.51 / 1.85 / 5.50 ms` | **`0.02 / 0.10 / 0.25 ms`** |
| Wave Peak Drift (108 cycles) | `-96.00 u` (`-3.20` blocks) | `-15.08 u` (`-0.50` blocks) | **`-0.73 u`** (`-0.02` blocks) |
| Wave Peak Span | `110.40 u` | `18.72 u` | **`0.92 u`** |
| Touch → Frame Exec (`p50 / p95`) | `3.97 / 6.39 ms` | `4.01 / 6.53 ms` | `6.57 / 9.89 ms` |
| Render → Display (`SF post2present`) | `35.83 ms` | `35.67 ms` | **`12.28 ms`** |
| **Total Touch → Display (`p50 / p95`)** | `~39.80 / ~42.39 ms` | `~39.68 / ~42.53 ms` | **`~18.85 / ~22.89 ms`** |

Full methodology, raw numbers, and wave screenshots are documented in [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) ([Русский](docs/BENCHMARKS.ru.md)). For contributors, see [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) ([Русский](docs/ARCHITECTURE.ru.md)).

---

## Repository Structure

```text
├── src/                  # C++23 mod source (core, platform, physics, sync, bench, ui)
├── java/                 # In-memory Android Java touch bridge (BmiTouchBridge.java)
├── third_party/          # Isolated upstream Click Between Frames (syzzi, MIT)
├── resources/            # Bundled SIL OFL fonts for Cyrillic UI rendering
├── scripts/build_dex.sh  # Compiles BmiTouchBridge.java -> embedded DEX header
├── tools/                # Reproducible benchmark suite (gd_touch_probe, gd_touch_bench.sh, wave_test.c)
├── docs/ARCHITECTURE.md  # System architecture, threads, DEX bridge & SimClock (EN / RU)
├── docs/BENCHMARKS.md    # Full benchmark methodology & comparison data (EN / RU)
├── about.md              # Geode Index mod description
└── mod.json              # Geode manifest (v0.3.0-beta.3, Geode 6.2.0, GD 2.2091)
```

---

## Building from Source

`src/platform/android/touch_bridge_dex.hpp` (compiled from `java/evga314/bmi/BmiTouchBridge.java`) is included in the repository so you can compile the C++ mod right away without installing JDK or Android Build-Tools (`d8`).

### Prerequisites (All Platforms)
- **Geode SDK `6.2.0`** (`GEODE_SDK` environment variable set) & **Geode CLI** (`geode`)
- **Android NDK r29** (or compatible, `ANDROID_NDK_ROOT` environment variable set)
- **CMake 3.21+** and **Ninja**

### Windows / Linux / macOS (Desktop)

The easiest way is using Geode CLI directly:

```bash
geode build -p android64
```

Or manually with CMake + Ninja (replace `$ANDROID_NDK_ROOT` with `%ANDROID_NDK_ROOT%` on Windows CMD or `$env:ANDROID_NDK_ROOT` in PowerShell):

```bash
cmake -B build -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-23 \
    -DANDROID_STL=c++_shared \
    -DGEODE_TARGET_PLATFORM=Android64 \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo

cmake --build build
```

### Android arm64 (Directly in Termux)

When building natively on an Android phone in Termux, pass the host Termux compiler to Geode's `Codegen` sub-build — otherwise CMake tries to link the host `Codegen` tool with the NDK cross-compiler (`cannot open Scrt1.o`):

```bash
cmake -B build -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-23 \
    -DANDROID_STL=c++_shared \
    -DGEODE_TARGET_PLATFORM=Android64 \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DGEODE_CODEGEN_CMAKE_ARGS="-DCMAKE_C_COMPILER=$(command -v clang);-DCMAKE_CXX_COMPILER=$(command -v clang++)"

cmake --build build
```

The resulting `.geode` package is created in `build/evga314.better_mobile_input.geode`.

### Rebuilding the Java Bridge DEX (Optional)

Only needed if you modify `java/evga314/bmi/BmiTouchBridge.java` (or want to independently verify `src/platform/android/touch_bridge_dex.hpp`). Requires **JDK (`javac`)** and **Android SDK Build-Tools (`d8` + `android.jar`)**:

```bash
./scripts/build_dex.sh
```
*(On Windows, run this via Git Bash or WSL.)*
---

## Optional Companion (Root / KernelSU / APatch)

BMI itself requires **no root**. For rooted Android devices using **KernelSU** or **APatch**, you can pair it with my open-source companion module **[SF Latency Tuner](https://github.com/Evga314/sf-latency-tuner)** to safely lower SurfaceFlinger phase offsets for even faster display response.

---

## Credits & License

- **Click Between Frames** by **syzzi** ([theyareonit/Click-Between-Frames](https://github.com/theyareonit/Click-Between-Frames), MIT License).
- **Rubik** & **Nunito** fonts (SIL Open Font License).
- Released under the [MIT License](LICENSE).
