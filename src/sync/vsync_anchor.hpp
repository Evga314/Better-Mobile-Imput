#pragma once
#include "display_monitor.hpp"
#include "../core/status.hpp"
#include <EGL/egl.h>
#include <array>
#include <cstdint>
#include <string>

namespace bmi::sync {

struct AnchorTelemetry {
    bool   locked       = false;
    double a2pMs        = 0.0;
    double l2pMs        = 0.0;
    double waitMs       = 0.0;
    double workMs       = 1.20;
    double phaseErrMs   = 0.0;
    int    latchMissCnt = 0;
    int    drainCnt     = 0;
};

struct AnchorWakePlan {
    bool    useAnchor     = false;
    int64_t targetLatchNs = 0;
    int64_t wakeTargetNs  = 0;
    int64_t periodNs      = 0;
    int64_t leadNs        = 0;
};

class VsyncAnchor {
public:
    void onSurfaceChanged();
    void onTimerReset();
    void onDisplayModeChanged(int64_t newPeriodNs, int newHz, int64_t deadlineHintNs);

    // Returns drifted frame count when leaving an active unpaused PlayLayer
    int updatePlayLayerActivity(bool nowInActiveLevel);

    // Called before eglSwapBuffers on GLThread
    void updateBeforeSwap(
        EGLDisplay dpy,
        EGLSurface surf,
        const DisplayUpdate& disp,
        int64_t lastWakeNs,
        int32_t heavyCooldown
    );

    // Computes next latch-locked wake target for Mode A pacing
    AnchorWakePlan computeWakePlan(int64_t nowNs, double marginMs);
    void           commitWakeTarget(int64_t targetLatchNs) { m_lastTargetLatchNs = targetLatchNs; }

    bool            isLocked() const { return m_active && m_hasRealLatch && m_anchorLatchNs > 0 && m_hwPeriodNs > 0; }
    AnchorTelemetry telemetry() const;

private:
    void disengage(bmi::core::RuntimeState state, int reasonTag, std::string reason);
    void setRuntimeOnce(bmi::core::RuntimeState state, int reasonTag, int detailTag, std::string reason);
    void resetPhaseOnly();

    static constexpr size_t kRingSize = 16;
    static constexpr size_t kRingMask = kRingSize - 1;

    std::array<uint64_t, kRingSize> m_frameIds{};
    std::array<int64_t,  kRingSize> m_frameWakeNs{};

    uint64_t m_frameCount        = 0;
    uint64_t m_lastEvalFrameId   = 0;
    int64_t  m_hwPeriodNs        = 0;
    int      m_currentHz         = 0;
    int64_t  m_anchorLatchNs     = 0;
    int64_t  m_lastTargetLatchNs = 0;
    int64_t  m_firstProbeNs      = 0;
    int64_t  m_lastLogNs         = 0;

    double   m_emaWorkMs         = 1.20;
    double   m_emaWaitMs         = -1.0;
    double   m_prevWaitMs        = -1.0;
    double   m_lastA2pMs         = 0.0;
    double   m_lastL2pMs         = 0.0;
    double   m_lastPhaseErrMs    = 0.0;

    int      m_drainCooldown     = 0;
    int      m_extraDrainSlots   = 0;
    int      m_desyncStreak      = 0;
    int      m_levelDesyncFrames = 0;
    int      m_noTimestampStreak = 0;
    int      m_latchMissCnt      = 0;
    int      m_drainCnt          = 0;

    bool     m_enabledOnSurf     = false;
    bool     m_everGotTimestamp  = false;
    bool     m_hasRealLatch      = false;
    bool     m_active            = false;
    bool     m_watchdogTripped   = false;
    bool     m_watchdogWarned    = false;
    bool     m_inActiveLevel     = false;
    int      m_lastRtReasonTag   = -1;
    int      m_lastRtDetailTag   = -1;
};

} // namespace bmi::sync
