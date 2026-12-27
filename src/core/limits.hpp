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
inline constexpr double kVsyncMarginDefaultMs = 1.25;

// Android Precision Fix input delivery window (ms)
inline constexpr double kInputWindowMinMs     = 0.0;
inline constexpr double kInputWindowMaxMs     = 20.0;
inline constexpr double kInputWindowDefaultMs = 1.5;

// SensorProbe automatic recommendation bounds (ms)
inline constexpr double kProbeRecWindowMinMs  = 0.2;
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

} // namespace bmi::limits
