# Benchmarks & Methodology

**English** | [Русский](BENCHMARKS.ru.md)

This document records the controlled three-way comparison between **Vanilla GD 2.2091 (RobTop Click Between Steps)**, **Stock Click Between Frames (syzzi)**, and **Better Mobile Input (BMI) + Android-Patched CBF**.

---

## Test Conditions

- **Device:** ASUS ROG Phone 9 (`ASUSAI2501B`, Snapdragon 8 Elite / `sun`)
- **OS & Display:** Android 16 (API 36), **185 Hz / 185 FPS**
- **SurfaceFlinger:** **Stock timings** (`app duration = 13.67 ms`, `SF duration = 10.50 ms`) — all root tweaks (including **SF Latency Tuner**) disabled during testing
- **Game & Level:** Geometry Dash `2.2091` (Geode `6.2.0`), level ID `154686609` (mini-wave, `4x` speed, Free Mode, vanilla `240 TPS`)
- **Touch Injection:** Direct Linux kernel `uinput/evdev` injector ([`tools/wave_test.c`](../tools/wave_test.c)) sending `37.300 ms` hold / `37.300 ms` release for `108 cycles` (`216 edges`, injector error `< 16 µs` avg). `37.3 ms` is intentionally non-multiple of both `240 TPS` (`4.167 ms`) and `185 Hz` (`5.405 ms`) so any tick snapping, batching, or clock drift is immediately exposed.
- **Measurement Tool:** Independent passive read-only Geode mod [`tools/gd_touch_probe`](../tools/gd_touch_probe) + [`tools/gd_touch_bench.sh`](../tools/gd_touch_bench.sh):
  - **Click Timing Spread & Wave Drift:** measured directly from actual wave trail turning points via `HardStreak::addPoint(CCPoint)` (`214` vertices per run).
  - **Touch → Frame Exec:** `CLOCK_MONOTONIC` wall time from kernel `evdev` timestamp until the render frame executes `GJBaseGameLayer::handleButton`.
  - **Render → Display:** Android `dumpsys SurfaceFlinger --timestats` (`post2present`).

---

## Results Comparison

| Metric | Vanilla CBS (GD 2.2091) | Stock CBF (syzzi) | BMI + Patched CBF |
| :--- | :---: | :---: | :---: |
| **Injector avg / max error** | `9.8 / 251.2 µs` | `15.8 / 355.3 µs` | `7.5 / 245.2 µs` |
| **Click Timing Error (`avg`)** | `1.11 ms` | `0.51 ms` | **`0.02 ms`** |
| **Click Timing Error (`p50 / p95 / max`)** | `0.21 / 3.96 / 6.46 ms` | `0.27 / 1.85 / 5.50 ms` | **`0.00 / 0.10 / 0.25 ms`** |
| **Hold (UP) Duration (`std` / `span`)** | `1.85 ms` / `10.42 ms` | `0.78 ms` / `6.17 ms` | **`0.04 ms` / `0.46 ms`** |
| **Release (DN) Duration (`std` / `span`)** | `1.65 ms` / `10.42 ms` | `0.94 ms` / `6.56 ms` | **`0.04 ms` / `0.46 ms`** |
| **UP vs DN Asymmetry** | `-0.804 ms` | `-0.115 ms` | **`-0.006 ms`** |
| **Net dY per Cycle** | `-0.9262 u/cyc` | `-0.1323 u/cyc` | **`-0.0067 u/cyc`** |
| **Peak Y Drift** (108 cycles, 1 block = 30 u) | `-96.00 u` (`-3.20` blocks) | `-15.08 u` (`-0.50` blocks) | **`-0.73 u`** (`-0.02` blocks) |
| **Peak Y Total Span** | `110.40 u` | `18.72 u` | **`0.92 u`** |
| **Touch → Game Queue (`p50 / p95 / max`)** | `3.71 / 6.18 / 8.52 ms` | `3.66 / 6.12 / 6.81 ms` | `3.69 / 6.16 / 6.95 ms` |
| **Touch → Frame Exec (`p50 / p95 / max`)** | `3.97 / 6.39 / 8.61 ms` | `4.01 / 6.53 / 7.37 ms` | `6.57 / 9.89 / 10.84 ms` |
| **Render → Display (`SF post2present`)** | `35.83 ms` (`p95 36 ms`) | `35.67 ms` (`p95 36 ms`) | **`12.28 ms`** (`p95 13 ms`) |
| **Total Touch → Display (`p50 / p95`)** | `~39.80 / ~42.39 ms` | `~39.68 / ~42.53 ms` | **`~18.85 / ~22.89 ms`** |
| **Measured FPS (`drawScene`)** | `185.62 FPS` | `185.55 FPS` | `185.49 FPS` |
| **Dropped / Janky Frames** | `0 / 0` | `0 / 0` | **`0 / 0`** |
| **BMI Internal (`clamped / resyncs / latchMiss`)** | — | — | **`0 (0.00%) / 0 / 0`** |

> **Why does `Touch → Frame Exec` span `6.57 ms` (p50) to `9.89 ms` (p95) while `Click Timing Error` is only `0.02 / 0.10 ms`?**
> `Touch → Frame Exec` measures wall-clock CPU time until the next discrete `185 FPS` render frame (`5.41 ms` period) wakes up and runs `handleButton`, plus `AndroidSimClock`'s `~3.58 ms` simulation anchor (`Input Window = 1.5 ms` + half-tick alignment). Because clicks arrive at random phases between `5.41 ms` frames, CPU wake time naturally varies by ~`5.4 ms`. Inside physics, however, CBF places the wave turning point retroactively at the exact nanosecond kernel timestamp (`t_evdev`) rather than the CPU wake time — so the physical interval between clicks stays locked to `37.30 ± 0.04 ms` (`0.00% clamped`). Meanwhile, BMI's async swap + Hardware VSync Anchor slashes display queue latency from `35.83 ms` to `12.28 ms`, delivering a net **−21.0 ms** drop in total `Touch → Display` latency.

---

## Visual Wave Comparison

### 1. Vanilla GD 2.2091 (RobTop Click Between Steps)
![Vanilla CBS Wave](images/vanilla-cbs.png)

### 2. Stock CBF (syzzi)
![Stock CBF Wave](images/stock-cbf.png)

### 3. Better Mobile Input + Android-Patched CBF
![BMI + Patched CBF Wave](images/bmi-patched-cbf.png)

---

## Reproducing the Benchmark

1. Build and install the read-only probe mod:
   ```bash
   ./tools/gd_touch_probe/build.sh
   ```
2. Compile the kernel touch injector (`tools/wave_test.c`) on a rooted Android test device:
   ```bash
   clang -O2 tools/wave_test.c -o ~/wave_test
   ```
3. Open level `154686609` in Geometry Dash and run:
   ```bash
   ./tools/gd_touch_bench.sh vanilla-cbs
   ./tools/gd_touch_bench.sh stock-cbf
   ./tools/gd_touch_bench.sh bmi+patched-cbf
   ```
