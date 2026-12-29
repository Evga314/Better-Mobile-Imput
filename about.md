# Better Mobile Input

Low-latency Android touch pipeline, hardware-anchored frame pacing, built-in precision tests, and an Android-tuned Click Between Frames engine - **no root required**.

> **Platform & Compatibility**
> - **Public Beta (`v0.3.0-beta.2`):** actively tested and refined. If you hit a bug on your device, export a diagnostic report from the **Tests** tab and open an issue on [GitHub](https://github.com/Evga314/Better-Mobile-Input/issues).
> - **Android only** (no iOS, Windows, or macOS support).
> - **Incompatible** with standalone **Click Between Frames** (`syzzi.click_between_frames`) and **CBF Lite** (`zmx.cbf-lite`), because an Android-patched CBF engine is already integrated.
> - **100% Vanilla option:** turn CBF **OFF** at any time to keep only BMI's touch and display optimizations with pure vanilla physics and no CBF watermark.

---

## What It Improves

### 1. Touch Input (No Physics Changes)
- **Unbuffered Touch Dispatch** (Android 11+): bypasses VSync touch batching (`View.requestUnbufferedDispatch`) for immediate 1:1 touch delivery.
- **Classic `ACTION_MOVE` Filter** (Android 8+): drops redundant finger-slide updates during unpaused Classic levels to cut input-queue overhead on 240-2000 Hz screens (automatically turns off in Platformer, Pause, Menus, and Editor).

### 2. Display & Frame Pacing
- **Async Swap (`eglSwapInterval(0)`)** + **Post-Swap FPS Limiter**: paces frames *after* `eglSwapBuffers` so incoming touches are never stalled behind frame sleep.
- **Hardware VSync Anchor** (Android 8+): locks frame wakeups to live SurfaceFlinger latch timestamps (`EGL_ANDROID_get_frame_timestamps`) with automatic refresh-rate tracking (60-185+ Hz).
- **Optional ADPF Hint** (Android 13+): reports GLThread frame work duration to Android PowerHAL (`APerformanceHintManager`).

### 3. Embedded Click Between Frames (Android-Patched)
Built on **Click Between Frames** by **syzzi** (`v1.5.2`), keeping its standard features and adding our Android-specific fixes and extensions:
- **Android Precision Fix (`AndroidSimClock`)**: anchors sub-tick clicks to `CLOCK_MONOTONIC` and `m_extraDelta`, using nanosecond kernel touch timestamps on Android 14+ to eliminate sub-tick drift and jitter.
- **Calibrated Input Window**: protects late OS touch packets from being clamped to tick boundaries (`0% clamped`).
- **Mid-Step Spawn Sync**: fixes CBF physics and trigger ordering bugs caused by delayed Spawn triggers queued mid-step.
- **Custom TPS Support** (experimental): detects non-240 TPS set by external mods *(note: altering TPS is banned on leaderboards; keep OFF for vanilla 240 TPS)*.

---

## Built-in Tests & Diagnostics

Open the **BMI** button from the **Pause menu**, **Level page**, or **My Level page** (full **EN / RU** UI with info buttons):

- **Touch Sensor Probe (5s)**: dedicated touch pad that measures real touchscreen polling rate (Hz), batching ratio, and Kernel -> UI delivery delay, then recommends a safe Input Window.
- **Virtual Kernel Wave Test**: injects nanosecond-accurate virtual clicks into a test level (Main Level ID: `154686609` | Test List ID: `2822551`) in both **Ideal (0 ms)** and **Sensor Profile** modes, with 5-second presets (`37.3/37.3`, `12.5/12.5` for 240 TPS Click on Steps, `7.3/7.3`) and custom ns/ms input.
- **Diagnostics Export**: copy report to clipboard, save `.txt` via the Android file picker, or send via Android Share Sheet.

---

## Real-Hardware Benchmark

Measured on **ASUS ROG Phone 9** (Android 16, **185 Hz / 185 FPS**, **stock SurfaceFlinger**, no root tweaks active) inside level `154686609` (mini-wave, 4x speed, Free Mode, vanilla 240 TPS).

All three runs received identical `37.3 / 37.3 ms` clicks (`108 cycles / 216 edges`) injected directly through the Linux kernel (`uinput/evdev`, avg error `< 16 us`) and recorded by an independent read-only probe (`GD Touch Probe` hooking `HardStreak::addPoint` + `SurfaceFlinger TimeStats`):

| Metric | Vanilla GD 2.2091 (RobTop CBS) | Stock CBF (syzzi) | Better Mobile Input + Patched CBF |
| :--- | :---: | :---: | :---: |
| **Click Timing Spread** (`avg / p95 / max`) | `1.11 / 3.96 / 6.46 ms` | `0.51 / 1.85 / 5.50 ms` | **`0.02 / 0.10 / 0.25 ms`** |
| **Hold / Release Span** (`min..max`) | `10.42 / 10.42 ms` | `6.17 / 6.56 ms` | **`0.46 / 0.46 ms`** |
| **Wave Peak Drift** (108 cycles) | `-96.00 u` (`-3.20` blocks) | `-15.08 u` (`-0.50` blocks) | **`-0.73 u`** (`-0.02` blocks) |
| **Wave Peak Total Span** | `110.40 u` | `18.72 u` | **`0.92 u`** |
| **Touch -> Frame Exec** (`p50 / p95`) | `3.97 / 6.39 ms` | `4.01 / 6.53 ms` | `6.57 / 9.89 ms` |
| **Render -> Display** (`SF post2present`) | `35.83 ms` | `35.67 ms` | **`12.28 ms`** |
| **Total Touch -> Display** (`p50 / p95`) | `~39.80 / ~42.39 ms` | `~39.68 / ~42.53 ms` | **`~18.85 / ~22.89 ms`** |
| **Frame Stability** (`dropped / janky`) | `0 / 0` | `0 / 0` | **`0 / 0`** (`0% clamped`, `0 resyncs`) |

- **~18.5x tighter click timing (`p95`)** and **~20x smaller wave drift span** than Stock CBF on Android.
- **-23.5 ms display pipeline latency** and **more than 2x lower total Touch -> Display latency** (`~18.85 ms` vs `~39.80 ms`) completely without root.
- Source code, wave comparison screenshots, and full methodology: [github.com/Evga314/Better-Mobile-Input](https://github.com/Evga314/Better-Mobile-Input).

---

## Optional (Root / Advanced)

Better Mobile Input works completely **without root**. If your device is rooted with **KernelSU** or **APatch** and you want to reduce visual display latency even further, you can pair BMI with my open-source companion module **[SF Latency Tuner](https://github.com/Evga314/sf-latency-tuner)** for safely lowering SurfaceFlinger phase offsets.

---

## Credits

- **syzzi** - original [Click Between Frames](https://github.com/theyareonit/Click-Between-Frames) engine (MIT License), patched and extended here for Android.
- **Rubik** & **Nunito** fonts (SIL Open Font License) for Cyrillic UI rendering.
