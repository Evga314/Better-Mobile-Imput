#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace bmi::limits {

// Target FPS: 0 = Auto-match display Hz, or fixed cap in [30..2400]
inline constexpr int64_t kTargetFpsAuto       = 0;
inline constexpr int64_t kTargetFpsMinNonZero = 30;
inline constexpr int64_t kTargetFpsMax        = 2400;
inline constexpr int64_t kTargetFpsDefault    = 0;

inline constexpr std::array<int64_t, 14> kTargetFpsPresets = {
    0, 60, 90, 120, 144, 165, 185, 240, 360, 480, 720, 960, 1200, 2400
};

// Hardware VSync Anchor safety margin (ms)
inline constexpr double kVsyncMarginMinMs     = 0.10;
inline constexpr double kVsyncMarginMaxMs     = 12.00;
inline constexpr double kVsyncMarginDefaultMs = 2.00;

// Custom TPS: 0 = Auto-detect, or manual value in [30.00 .. 10000.00]
inline constexpr double kCustomTpsAuto       = 0.0;
inline constexpr double kCustomTpsMinNonZero = 30.0;
inline constexpr double kCustomTpsMax        = 10000.0;
inline constexpr double kCustomTpsDefault    = 0.0;

inline constexpr std::array<double, 14> kCustomTpsPresets = {
    0.0, 60.0, 120.0, 144.0, 185.0, 240.0, 360.0, 370.0, 480.0, 720.0, 960.0, 1440.0, 1850.0, 2400.0
};

// Android Precision Fix input delivery window (ms)
inline constexpr double kInputWindowMinMs     = 0.0;
inline constexpr double kInputWindowMaxMs     = 20.0;
inline constexpr double kInputWindowDefaultMs = 0.0;

// SensorProbe automatic recommendation bounds (ms)
inline constexpr double kProbeRecWindowMinMs  = 0.0;
inline constexpr double kProbeRecWindowMaxMs  = 18.0;
inline constexpr double kProbeMinDeltaMs      = 0.08;
inline constexpr double kProbeMaxDeltaMs      = 25.0;

// Valid display refresh bounds for DisplayMonitor (24..500 Hz)
inline constexpr int     kDisplayMinHz        = 24;
inline constexpr int     kDisplayMaxHz        = 500;
inline constexpr int64_t kDisplayMinPeriodNs  = 2'000'000LL;   // 500 Hz
inline constexpr int64_t kDisplayMaxPeriodNs  = 42'000'000LL;  // ~23.8 Hz

// DisplayMonitor polling and hysteresis
inline constexpr int64_t kDisplayPollIntervalNs = 250'000'000LL; // 250 ms
inline constexpr double  kDisplayNoiseRatio     = 0.015;         // 1.5% jitter tolerance
inline constexpr int     kDisplayDebounceCount  = 2;             // 2 consecutive matching polls

// VSync Anchor startup watchdog thresholds (only if zero valid timestamps ever received)
inline constexpr int     kWatchdogMinFrames   = 60;
inline constexpr int64_t kWatchdogMinNs       = 1'500'000'000LL; // 1.5 s

// Virtual Kernel WaveRunner preset & custom limits (each built-in preset runs ~5.0s)
inline constexpr double kWaveStdHoldMs        = 37.3;
inline constexpr double kWaveStdRelMs         = 37.3;
inline constexpr int    kWaveStdCycles        = 67;   // ~5.00s (134 edges)
inline constexpr double kWaveCosHoldMs        = 12.5; // Exact 3/240s ticks for 240 TPS Click-on-Steps
inline constexpr double kWaveCosRelMs         = 12.5;
inline constexpr int    kWaveCosCycles        = 200;  //  5.00s (400 edges)
inline constexpr double kWaveFastHoldMs       = 7.3;
inline constexpr double kWaveFastRelMs        = 7.3;
inline constexpr int    kWaveFastCycles       = 342;  // ~4.99s (684 edges)
// Exact whole-ms presets for UI Thread Pipeline (1 ms MotionEvent API) & API < 34
inline constexpr double kWaveUiStdHoldMs      = 37.0;
inline constexpr double kWaveUiStdRelMs       = 37.0;
inline constexpr int    kWaveUiStdCycles      = 67;   // ~4.96s (134 edges)
inline constexpr double kWaveUiCosHoldMs      = 25.0; // Exact 6/240s ticks in whole ms for 240 TPS CoS
inline constexpr double kWaveUiCosRelMs       = 25.0;
inline constexpr int    kWaveUiCosCycles      = 100;  //  5.00s (200 edges)
inline constexpr double kWaveUiFastHoldMs     = 7.0;
inline constexpr double kWaveUiFastRelMs      = 7.0;
inline constexpr int    kWaveUiFastCycles     = 357;  // ~5.00s (714 edges)
inline constexpr double kWaveDurMinMs         = 1.0;
inline constexpr double kWaveDurMaxMs         = 500.0;
inline constexpr int    kWaveCyclesMin        = 5;
inline constexpr int    kWaveCyclesMax        = 2000;

// Single-source-of-truth validation & clamping helpers
inline bool isValidTargetFps(int64_t fps) {
    return fps == kTargetFpsAuto || (fps >= kTargetFpsMinNonZero && fps <= kTargetFpsMax);
}

inline int64_t clampTargetFps(int64_t fps) {
    if (fps <= 0) return kTargetFpsAuto;
    return std::clamp(fps, kTargetFpsMinNonZero, kTargetFpsMax);
}

inline bool isValidVsyncMarginMs(double ms) {
    return std::isfinite(ms) && ms >= kVsyncMarginMinMs && ms <= kVsyncMarginMaxMs;
}

inline double clampVsyncMarginMs(double ms) {
    if (!std::isfinite(ms)) return kVsyncMarginDefaultMs;
    double rounded = std::round(ms * 100.0) / 100.0;
    return std::clamp(rounded, kVsyncMarginMinMs, kVsyncMarginMaxMs);
}

inline bool isValidInputWindowMs(double ms) {
    return std::isfinite(ms) && ms >= kInputWindowMinMs && ms <= kInputWindowMaxMs;
}

inline double clampInputWindowMs(double ms) {
    if (!std::isfinite(ms)) return kInputWindowDefaultMs;
    double rounded = std::round(ms * 10.0) / 10.0;
    return std::clamp(rounded, kInputWindowMinMs, kInputWindowMaxMs);
}

inline bool isValidWaveDurationMs(double ms) {
    return std::isfinite(ms) && ms >= kWaveDurMinMs && ms <= kWaveDurMaxMs;
}

inline double clampWaveDurationMs(double ms, bool allowNanos) {
    if (!std::isfinite(ms)) return kWaveStdHoldMs;
    double c = std::clamp(ms, kWaveDurMinMs, kWaveDurMaxMs);
    if (!allowNanos) return std::round(c);
    return std::round(c * 1'000'000.0) / 1'000'000.0; // 1 ns resolution in ms
}

inline bool isValidWaveCycles(int64_t cycles) {
    return cycles >= kWaveCyclesMin && cycles <= kWaveCyclesMax;
}

inline int clampWaveCycles(int64_t cycles) {
    return static_cast<int>(std::clamp<int64_t>(cycles, kWaveCyclesMin, kWaveCyclesMax));
}

inline bool isValidCustomTps(double tps) {
    if (!std::isfinite(tps)) return false;
    return (std::abs(tps) < 1e-6) || (tps >= kCustomTpsMinNonZero && tps <= kCustomTpsMax);
}

inline double clampCustomTps(double tps) {
    if (!std::isfinite(tps) || tps <= 0.0) return kCustomTpsAuto;
    double rounded = std::round(tps * 100.0) / 100.0;
    return std::clamp(rounded, kCustomTpsMinNonZero, kCustomTpsMax);
}

} // namespace bmi::limits
