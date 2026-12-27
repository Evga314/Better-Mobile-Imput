#pragma once
#include <EGL/egl.h>
#include <atomic>
#include <cstdint>

namespace bmi::sync {

struct DisplayUpdate {
    bool    valid          = false;
    bool    modeChanged    = false;
    bool    usingEglSource = false;
    int64_t periodNs       = 0;
    int     hzBucket       = 0;
    int64_t deadlineHintNs = 0;
};

// Hybrid DisplayMonitor (Variant 4):
// - Primary: EGL_COMPOSITE_INTERVAL_ANDROID polled by real-time CLOCK_MONOTONIC (every 250ms),
//   completely independent of FPS, VSync Anchor pause state, or frame counters.
// - Noise filter (1.5%) + debounce (2 consecutive polls) prevents LTPO single-sample glitches.
// - Fallback: one-shot JNI Display.getRefreshRate() on startup and surface recreation.
class DisplayMonitor {
public:
    static DisplayMonitor& get();

    void onSurfaceChanged();

    // Must be called on GLThread once per frame (very cheap: only hits EGL every 250ms)
    DisplayUpdate poll(EGLDisplay dpy, EGLSurface surf, int64_t nowNs);

    int64_t periodNs() const { return m_sharedPeriodNs.load(std::memory_order_relaxed); }
    int     hzBucket() const { return m_sharedHz.load(std::memory_order_relaxed); }
    bool    usingEglSource() const { return m_usingEglSource; }

private:
    DisplayMonitor() = default;
    void tryJniFallback();
    void commitPeriod(int64_t newPeriodNs, bool fromEgl);

    int64_t m_lastPollNs       = 0;
    int64_t m_activePeriodNs   = 0;
    int     m_activeHz         = 0;
    int64_t m_lastDeadlineNs   = 0;
    int64_t m_candPeriodNs     = 0;
    int     m_candStreak       = 0;
    bool    m_usingEglSource   = false;
    bool    m_jniAttempted     = false;
    bool    m_eglTimestampsOn  = false;

    std::atomic<int64_t> m_sharedPeriodNs{0};
    std::atomic<int>     m_sharedHz{0};
};

} // namespace bmi::sync
