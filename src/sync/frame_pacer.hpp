#pragma once
#include "vsync_anchor.hpp"
#include <EGL/egl.h>
#include <atomic>
#include <cstdint>
#include <mutex>

namespace bmi::sync {

struct SyncSnapshot {
    int    hwHz          = 0;
    bool   eglHzSource   = false;
    double a2pMs         = 0.0;
    double l2pMs         = 0.0;
    double waitMs        = 0.0;
    double workMs        = 0.0;
    double phaseErrMs    = 0.0;
    int    latchMissCnt  = 0;
    int    overrunCnt    = 0;
    int    drainCnt      = 0;
    bool   anchorActive  = false;
};

class FramePacer {
public:
    static FramePacer& get();

    void onSurfaceChanged();
    void beforeDrawScene();
    void afterDrawScene(int64_t drawNs, EGLDisplay dpy, EGLSurface surf);
    void onPostSwap(int64_t preSwapNs, int64_t swapNs);

    int          updatePlayLayerActivity(bool nowInActiveLevel);
    SyncSnapshot snapshot() const;

private:
    FramePacer() = default;
    void    ensureTimerSlack();
    void    paceFrame();
    int64_t resolveBasePeriodNs() const;
    void    publishSnapshot();

    VsyncAnchor m_anchor;

    int64_t m_nextFixedFrameNs = 0;
    int64_t m_lastWakeNs       = 0;
    int64_t m_lastSleepOverNs  = 0;
    int64_t m_glGapNs          = 0;
    int64_t m_drawNs           = 0;
    int64_t m_syncNs           = 0;
    int64_t m_preSwapNs        = 0;
    int64_t m_swapNs           = 0;
    int     m_overrunCnt       = 0;
    int     m_lastPacerRtTag   = -1;
    bool    m_slackDone        = false;

    std::atomic<int64_t> m_spinMarginNs{1'000'000LL};
    std::atomic<int32_t> m_heavyCooldown{0};

    mutable std::mutex m_snapMutex;
    SyncSnapshot       m_snapshot{};
};

} // namespace bmi::sync
