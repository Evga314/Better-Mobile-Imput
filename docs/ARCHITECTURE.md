# Better Mobile Input Architecture

**English** | [Русский](ARCHITECTURE.ru.md)

This document explains how **Better Mobile Input (BMI)** is structured for developers and contributors: module layers, Android threading, the in-memory Java DEX bridge, and the core input/frame-pacing algorithms.

---

## 1. Module Layers

BMI follows a strict one-way dependency hierarchy (lower layers never depend on upper layers):

```text
  src/ui/                Native GD UI (BmiPopup, SensorProbePopup, HelpPopup, EN/RU i18n)
       │
  src/bench/             SensorProbe, Virtual Kernel WaveRunner, TraceCollector, ReportBuilder
       │
  src/physics/  src/sync/
  ├─ cbf_adapter         ├─ frame_pacer (Post-Swap limiter + VSync Anchor integration)
  ├─ sim_clock           ├─ vsync_anchor (EGL_ANDROID_get_frame_timestamps)
  ├─ spawn_sync          └─ display_monitor (live display Hz polling)
  └─ custom_tps
       │
  third_party/cbf_upstream/   Isolated Click Between Frames v1.5.2 (syzzi, MIT)
       │
  src/platform/android/  TouchBridge (JNI + in-memory DEX), EGL hooks (arm64), ADPF PowerHAL
       │
  src/core/              Limits (shared bounds), Clock (CLOCK_MONOTONIC), StatusRegistry, Config
```

---

## 2. Threading Model & Touch Path

Three threads matter for Geometry Dash latency on Android:

1. **Android UI Thread (`View` / `MotionEvent`):** receives raw touch packets from kernel `InputDispatcher` and dispatches them to `Cocos2dxGLSurfaceView`.
2. **GLThread (`CCDirector::drawScene`, physics & OpenGL ES):** executes `GJBaseGameLayer` ticks, embedded CBF, and calls `eglSwapBuffers`.
3. **SurfaceFlinger (Android compositor):** latches each completed GPU buffer before hardware VSync and scans it out to the display panel.

`Config` stores settings in `std::atomic` fields so `GLThread` and `UI Thread` read them lock-free. All Android `View` mutations (attaching the touch listener, `requestUnbufferedDispatch`, Share Sheet intents) are marshalled onto the `UI Thread` inside `TouchBridge`.

---

## 3. Why an In-Memory DEX Bridge (`BmiTouchBridge.java`)?

A Geode mod on Android is a native `.so` shared library without its own APK, so it cannot ship Java classes directly inside Geometry Dash's APK.

- [`scripts/build_dex.sh`](../scripts/build_dex.sh) compiles [`java/evga314/bmi/BmiTouchBridge.java`](../java/evga314/bmi/BmiTouchBridge.java) with `javac` + `d8` into Android `.dex` bytecode and embeds it as a `uint8_t[]` array in `src/platform/android/touch_bridge_dex.hpp` (auto-generated and committed to the repo so desktop/Termux builds do not require `javac`/`d8`; anyone can audit `BmiTouchBridge.java` and regenerate it via `./scripts/build_dex.sh`).
- At runtime, `src/platform/android/touch_bridge.cpp` feeds that byte buffer directly into `dalvik.system.InMemoryDexClassLoader` (Android 8+, API 26+) with zero temporary files written to disk.
- The loaded `BmiTouchBridge` class handles four Android-side tasks:
  1. calling `View.requestUnbufferedDispatch(SOURCE_ANY)` (Android 11+);
  2. filtering redundant `ACTION_MOVE` events during active Classic levels while chaining any pre-existing `OnTouchListener`;
  3. capturing up to `16,384` `MotionEvent` timestamps (`getEventTimeNanos()` on API 34+, `getEventTime()` on API 26-33) for the 5-second `SensorProbe`;
  4. launching the Android Share Sheet (`Intent.ACTION_SEND`) for diagnostic report export.

---

## 4. Physics Precision: `AndroidSimClock`, `SpawnSync`, and `CustomTps`

- **Isolated Upstream CBF:** [`third_party/cbf_upstream/`](../third_party/cbf_upstream) mirrors `syzzi/Click-Between-Frames v1.5.2` with a minimal set of hooks into `cbf_adapter` (see [`third_party/cbf_upstream/INTEGRATION_POINTS.md`](../third_party/cbf_upstream/INTEGRATION_POINTS.md)).
- **`AndroidSimClock` (`src/physics/sim_clock.cpp`):** uneven mobile frame deltas cause sub-tick drift under naive frame-delta interpolation. `AndroidSimClock` anchors simulation time to `CLOCK_MONOTONIC` and Geometry Dash's `m_extraDelta`:
  $$\text{targetEnd} = t_{\text{frame}} - \text{extraWall} - \frac{1}{2}\text{stepWall} - \text{inputWindow}$$
  The `inputWindow` buffer absorbs `Kernel -> UI -> GLThread` delivery latency so late touch packets are not clamped to tick boundaries (`clamped = 0%`).
- **`MidStepSpawnSync` (`src/physics/spawn_sync.cpp`):** hooks `GJEffectManager::updateSpawnTriggers(float)` and defers delayed Spawn triggers queued during a mid-step CBF click to the next tick boundary, preserving vanilla `Move/Rotate` vs `Spawn` execution order.
- **`CustomTpsTracker` (`src/physics/custom_tps.cpp`):** optionally detects non-240 TPS set by external mods from actual tick count vs `modifiedDelta` (locks after 3 matching frames) and resets cleanly to `240 TPS` on pause or disable.

---

## 5. Frame Pipeline: `egl_hooks`, `VSyncAnchor`, and `FramePacer`

- **Post-Swap Hook (`src/platform/android/egl_hooks.cpp`):** a normal FPS limiter sleeps *before* rendering, stalling newly arrived touches behind frame sleep. BMI patches the `eglSwapBuffers` dispatch slot inside `libEGL.so` (arm64-v8a) and paces **right after** `eglSwapBuffers` using `CLOCK_MONOTONIC`, `prctl(PR_SET_TIMERSLACK, 1)`, and a short spin tail (falling back to pre-`drawScene` pacing if the slot is read-only).
- **Hardware VSync Anchor (`src/sync/vsync_anchor.cpp`):** queries `EGL_ANDROID_get_frame_timestamps` (`EGL_COMPOSITION_LATCH_TIME_ANDROID`, `EGL_RENDERING_COMPLETE_TIME_ANDROID`) to wake each frame right before SurfaceFlinger latches it:
  $$t_{\text{wake}} = t_{\text{nextLatch}} - (\text{emaWork} + \text{safetyMargin})$$
  This keeps the SurfaceFlinger buffer queue minimal (~1 frame instead of 2-3), cutting `post2present` from ~36 ms down to ~12 ms without root.

---

## 6. Two-Layer Subsystem Status

Every one of the 9 subsystems reports two independent states to `StatusRegistry`:
1. **Capability (Device / OS Support)** — detected once at startup;
2. **Runtime State** — updated live (`ACTIVE`, `PAUSED`, `DISABLED`, `FALLBACK`, `FAILED`).

This lets the UI and `ReportBuilder` clearly distinguish an unsupported OS feature from one that is intentionally paused (for example, `VSyncAnchor` automatically pausing when a fixed `Target FPS` differs from the active screen refresh rate).
