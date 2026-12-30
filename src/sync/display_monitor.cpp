#include "display_monitor.hpp"
#include "../core/limits.hpp"
#include "../core/status.hpp"
#include "../platform/android/egl_hooks.hpp"
#include "../platform/android/jni_env.hpp"
#include <Geode/Geode.hpp>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace bmi::sync {

namespace {

bool isWithinTolerance(int64_t a, int64_t b, double ratio) {
    if (a <= 0 || b <= 0) return false;
    double diff = std::abs(static_cast<double>(a - b));
    return diff <= static_cast<double>(b) * ratio;
}

} // namespace

DisplayMonitor& DisplayMonitor::get() {
    static DisplayMonitor inst;
    return inst;
}

void DisplayMonitor::onSurfaceChanged() {
    m_lastPollNs      = 0;
    m_candPeriodNs    = 0;
    m_candStreak      = 0;
    m_jniAttempted    = false;
    m_eglTimestampsOn = false;
}

void DisplayMonitor::commitPeriod(int64_t newPeriodNs, bool fromEgl) {
    int newHz = static_cast<int>(std::llround(1e9 / static_cast<double>(newPeriodNs)));
    m_activePeriodNs = newPeriodNs;
    m_activeHz       = newHz;
    m_usingEglSource = fromEgl;
    m_sharedPeriodNs.store(newPeriodNs, std::memory_order_relaxed);
    m_sharedHz.store(newHz, std::memory_order_relaxed);

    char capBuf[96];
    char rtBuf[96];
    double periodMs = static_cast<double>(newPeriodNs) / 1e6;
    if (fromEgl) {
        std::snprintf(capBuf, sizeof(capBuf), "EGL compositor timing active");
        std::snprintf(rtBuf, sizeof(rtBuf), "%d Hz (%.3f ms via EGL)", newHz, periodMs);
        bmi::core::StatusRegistry::get().setBoth(
            bmi::core::SubsystemId::DisplayMonitor,
            bmi::core::Capability::Supported, capBuf,
            bmi::core::RuntimeState::Active, rtBuf
        );
    } else {
        std::snprintf(capBuf, sizeof(capBuf), "Display API fallback (EGL compositor timing unavailable)");
        std::snprintf(rtBuf, sizeof(rtBuf), "%d Hz (%.3f ms via Display API)", newHz, periodMs);
        bmi::core::StatusRegistry::get().setBoth(
            bmi::core::SubsystemId::DisplayMonitor,
            bmi::core::Capability::Limited, capBuf,
            bmi::core::RuntimeState::Active, rtBuf
        );
    }
}

void DisplayMonitor::tryJniFallback() {
    if (m_jniAttempted) return;
    m_jniAttempted = true;

    float hz = bmi::platform::queryDisplayRefreshRateHz();
    if (std::isfinite(hz) &&
        hz >= static_cast<float>(bmi::limits::kDisplayMinHz) &&
        hz <= static_cast<float>(bmi::limits::kDisplayMaxHz)) {
        int64_t periodNs = static_cast<int64_t>(std::llround(1e9 / static_cast<double>(hz)));
        if (periodNs >= bmi::limits::kDisplayMinPeriodNs && periodNs <= bmi::limits::kDisplayMaxPeriodNs) {
            commitPeriod(periodNs, false);
        }
    }
}

DisplayUpdate DisplayMonitor::poll(EGLDisplay dpy, EGLSurface surf, int64_t nowNs) {
    DisplayUpdate out{};
    out.valid          = (m_activePeriodNs > 0);
    out.usingEglSource = m_usingEglSource;
    out.periodNs       = m_activePeriodNs;
    out.hzBucket       = m_activeHz;
    out.deadlineHintNs = m_lastDeadlineNs;

    // Poll strictly by monotonic wall time (250ms) or immediately when not yet initialized
    if (m_lastPollNs > 0 && m_activePeriodNs > 0 &&
        (nowNs - m_lastPollNs) < bmi::limits::kDisplayPollIntervalNs) {
        return out;
    }
    m_lastPollNs = nowNs;

    auto& egl = bmi::platform::getEglApi();
    if (egl.hasTimestamps && dpy != EGL_NO_DISPLAY && surf != EGL_NO_SURFACE) {
        if (!m_eglTimestampsOn) {
            if (egl.surfaceAttrib(dpy, surf, EGL_TIMESTAMPS_ANDROID, EGL_TRUE) == EGL_TRUE) {
                m_eglTimestampsOn = true;
            }
        }

        const EGLint cNames[2] = {
            EGL_COMPOSITE_INTERVAL_ANDROID,
            EGL_COMPOSITE_DEADLINE_ANDROID
        };
        int64_t cVals[2] = {
            EGL_TIMESTAMP_INVALID_ANDROID,
            EGL_TIMESTAMP_INVALID_ANDROID
        };

        if (egl.getCompTiming(dpy, surf, 2, cNames, cVals) == EGL_TRUE) {
            int64_t intervalNs = cVals[0];
            int64_t deadlineNs = cVals[1];
            if (deadlineNs > 0) {
                m_lastDeadlineNs   = deadlineNs;
                out.deadlineHintNs = deadlineNs;
            }

            if (intervalNs >= bmi::limits::kDisplayMinPeriodNs &&
                intervalNs <= bmi::limits::kDisplayMaxPeriodNs) {
                if (m_activePeriodNs <= 0 || !m_usingEglSource) {
                    // Initial lock or upgrade from JNI fallback to exact EGL timing
                    bool changed = (m_activePeriodNs > 0 && !isWithinTolerance(intervalNs, m_activePeriodNs, bmi::limits::kDisplayNoiseRatio));
                    commitPeriod(intervalNs, true);
                    m_candPeriodNs = 0;
                    m_candStreak   = 0;
                    out.valid          = true;
                    out.modeChanged    = changed;
                    out.usingEglSource = true;
                    out.periodNs       = m_activePeriodNs;
                    out.hzBucket       = m_activeHz;
                    return out;
                }

                if (isWithinTolerance(intervalNs, m_activePeriodNs, bmi::limits::kDisplayNoiseRatio)) {
                    // Stable mode (ignore +-1ns driver rounding jitter)
                    m_candPeriodNs = 0;
                    m_candStreak   = 0;
                    return out;
                }

                // Candidate Hz change (LTPO / Armoury Crate / thermal throttle): require 2 consecutive matching polls
                if (m_candPeriodNs > 0 && isWithinTolerance(intervalNs, m_candPeriodNs, bmi::limits::kDisplayNoiseRatio)) {
                    m_candStreak++;
                } else {
                    m_candPeriodNs = intervalNs;
                    m_candStreak   = 1;
                }

                if (m_candStreak >= bmi::limits::kDisplayDebounceCount) {
                    int oldHz = m_activeHz;
                    commitPeriod(intervalNs, true);
                    m_candPeriodNs = 0;
                    m_candStreak   = 0;
                    geode::log::info("BMI DisplayMonitor: refresh rate changed {} Hz -> {} Hz ({:.3f} ms)",
                        oldHz, m_activeHz, static_cast<double>(m_activePeriodNs) / 1e6);
                    out.valid          = true;
                    out.modeChanged    = true;
                    out.usingEglSource = true;
                    out.periodNs       = m_activePeriodNs;
                    out.hzBucket       = m_activeHz;
                }
                return out;
            }
        }
    }

    // EGL compositor timing did not yield a valid interval -> try one-shot JNI fallback
    // (also re-runs once after surface recreation on non-EGL devices to catch OS Hz changes)
    if (!m_jniAttempted && (!m_usingEglSource || m_activePeriodNs <= 0)) {
        int64_t prevPeriod = m_activePeriodNs;
        tryJniFallback();
        bool changed = (prevPeriod > 0 && m_activePeriodNs > 0 &&
                        !isWithinTolerance(m_activePeriodNs, prevPeriod, bmi::limits::kDisplayNoiseRatio));
        out.valid          = (m_activePeriodNs > 0);
        out.modeChanged    = changed;
        out.usingEglSource = m_usingEglSource;
        out.periodNs       = m_activePeriodNs;
        out.hzBucket       = m_activeHz;
    }
    return out;
}

} // namespace bmi::sync
