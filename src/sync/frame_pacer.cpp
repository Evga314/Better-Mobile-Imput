#include "frame_pacer.hpp"
#include "../bench/live_runner.hpp"
#include "display_monitor.hpp"
#include "../core/clock.hpp"
#include "../core/config.hpp"
#include "../core/limits.hpp"
#include "../core/status.hpp"
#include "../platform/android/adpf_session.hpp"
#include "../platform/android/egl_hooks.hpp"
#include <Geode/Geode.hpp>
#include <cmath>

using namespace geode::prelude;

namespace bmi::sync {

FramePacer& FramePacer::get() {
    static FramePacer inst;
    return inst;
}

void FramePacer::ensureTimerSlack() {
    if (m_slackDone) return;
    m_slackDone = true;
    int64_t spin = bmi::clock::configureThreadTimerSlack();
    m_spinMarginNs.store(spin, std::memory_order_relaxed);
    log::info("BMI: GLThread timer slack configured (spin tail = {:.2f} ms)", static_cast<double>(spin) / 1e6);
}

void FramePacer::onSurfaceChanged() {
    DisplayMonitor::get().onSurfaceChanged();
    m_anchor.onSurfaceChanged();
    m_nextFixedFrameNs = 0;
    bmi::core::Config::get().resetTimerPending.store(true, std::memory_order_release);
    publishSnapshot();
}

int FramePacer::updatePlayLayerActivity(bool nowInActiveLevel) {
    return m_anchor.updatePlayLayerActivity(nowInActiveLevel);
}

int64_t FramePacer::resolveBasePeriodNs() const {
    auto& cfg = bmi::core::Config::get();
    if (cfg.enableFpsLimit.load(std::memory_order_relaxed)) {
        int64_t fps = cfg.targetFps.load(std::memory_order_relaxed);
        if (fps > 0) return static_cast<int64_t>(std::llround(1e9 / static_cast<double>(fps)));
    }
    int64_t hwP = DisplayMonitor::get().periodNs();
    if (hwP >= bmi::limits::kDisplayMinPeriodNs && hwP <= bmi::limits::kDisplayMaxPeriodNs) {
        return hwP;
    }
    return 0;
}

void FramePacer::beforeDrawScene() {
    if (!bmi::platform::isPostSwapHookActive()) {
        paceFrame();
    }
    int64_t tDrawStart = bmi::clock::nowMonotonicNs();
    m_glGapNs = (m_lastWakeNs > 0) ? (tDrawStart - m_lastWakeNs) : 0;
}

void FramePacer::afterDrawScene(int64_t drawNs, EGLDisplay dpy, EGLSurface surf) {
    m_drawNs = drawNs;
    int64_t baseNs = resolveBasePeriodNs();
    int64_t slowThreshNs = (baseNs > 0) ? ((baseNs * 80) / 100) : 4'500'000LL;
    if (baseNs > 0 && drawNs >= ((baseNs * 88) / 100)) {
        m_heavyCooldown.store(12, std::memory_order_relaxed);
    }
    if (bmi::core::Config::get().debugLog.load(std::memory_order_relaxed) && drawNs >= slowThreshNs) {
        static int64_t s_lastSlowLogNs = 0;
        static int     s_suppressedSlow = 0;
        int64_t logNow = bmi::clock::nowMonotonicNs();
        if (logNow - s_lastSlowLogNs >= 2'000'000'000LL) {
            s_lastSlowLogNs = logNow;
            log::warn("BMI: SLOW drawScene = {:.2f}ms (thresh={:.2f}ms, suppressed={})",
                static_cast<double>(drawNs) / 1e6,
                static_cast<double>(slowThreshNs) / 1e6,
                s_suppressedSlow);
            s_suppressedSlow = 0;
        } else {
            s_suppressedSlow++;
        }
    }

    int64_t tSyncStart = bmi::clock::nowMonotonicNs();
    auto disp = DisplayMonitor::get().poll(dpy, surf, tSyncStart);
    m_anchor.updateBeforeSwap(
        dpy, surf, disp,
        m_lastWakeNs,
        m_heavyCooldown.load(std::memory_order_relaxed)
    );
    int64_t tSyncEnd = bmi::clock::nowMonotonicNs();
    m_syncNs = tSyncEnd - tSyncStart;

    bmi::platform::setLastSyncEndNs(tSyncEnd);
    publishSnapshot();
    bmi::bench::LiveRunner::get().onDrawSceneTick(tSyncEnd);
}

void FramePacer::onPostSwap(int64_t preSwapNs, int64_t swapNs) {
    m_preSwapNs = preSwapNs;
    m_swapNs    = swapNs;
    paceFrame();
}

void FramePacer::paceFrame() {
    auto& cfg = bmi::core::Config::get();
    ensureTimerSlack();

    if (cfg.resetTimerPending.exchange(false, std::memory_order_acq_rel)) {
        m_nextFixedFrameNs = 0;
        m_lastWakeNs       = 0;
        m_lastSleepOverNs  = 0;
        m_anchor.onTimerReset();
    }

    bool limitOn      = cfg.enableFpsLimit.load(std::memory_order_relaxed);
    bool asyncSwapOn  = cfg.disableVsync.load(std::memory_order_relaxed);
    int64_t targetFps = cfg.targetFps.load(std::memory_order_relaxed);

    // Exclude blocking eglSwapInterval(1) VSync wait from ADPF CPU work; pause ADPF when uncapped
    int64_t baseNs      = resolveBasePeriodNs();
    int64_t adpfWorkNs  = m_drawNs + m_syncNs + (asyncSwapOn ? m_swapNs : 0);
    bool    uncappedFps = (asyncSwapOn && !limitOn);
    bmi::platform::AdpfSession::get().update(baseNs, adpfWorkNs, uncappedFps);

    // Update PostSwapHook runtime state ONLY on transitions (zero per-frame heap alloc / mutex lock)
    auto setPacerState = [&](int tag, bmi::core::RuntimeState rt, const char* msg) {
        if (m_lastPacerRtTag == tag) return;
        m_lastPacerRtTag = tag;
        bmi::core::StatusRegistry::get().setRuntime(bmi::core::SubsystemId::PostSwapHook, rt, msg);
    };

    if (!limitOn) {
        setPacerState(0, bmi::core::RuntimeState::Off, "FPS Limiter OFF");
        m_nextFixedFrameNs = 0;
        m_lastWakeNs       = 0;
        m_lastSleepOverNs  = 0;
        m_anchor.onTimerReset();
        return;
    }

    if (baseNs <= 0) {
        setPacerState(1, bmi::core::RuntimeState::Paused, "Waiting for display Hz");
        m_nextFixedFrameNs = 0;
        m_lastWakeNs       = 0;
        m_lastSleepOverNs  = 0;
        m_anchor.onTimerReset();
        return;
    }

    // If system VSync is ON (eglSwapInterval 1) and Target FPS is Auto (0), avoid sleeping on top of VSync
    if (!asyncSwapOn && targetFps == 0) {
        setPacerState(2, bmi::core::RuntimeState::Paused, "Paused: system VSync active (Auto Hz)");
        m_nextFixedFrameNs = 0;
        m_lastWakeNs       = 0;
        m_lastSleepOverNs  = 0;
        m_anchor.onTimerReset();
        return;
    }

    if (bmi::platform::isPostSwapHookActive()) {
        setPacerState(3, bmi::core::RuntimeState::Active, "Post-swap pacing active");
    } else {
        setPacerState(4, bmi::core::RuntimeState::Active, "Pre-drawScene pacing fallback");
    }

    int64_t now        = bmi::clock::nowMonotonicNs();
    int64_t spinMargin = m_spinMarginNs.load(std::memory_order_relaxed);

    // Mode A: Direct Hardware VSync Anchor
    double marginMs = bmi::limits::clampVsyncMarginMs(cfg.vsyncMarginMs.load(std::memory_order_relaxed));
    auto plan = m_anchor.computeWakePlan(now, marginMs);
    if (plan.useAnchor) {
        m_nextFixedFrameNs = 0;

        if (plan.wakeTargetNs <= now) {
            int64_t overNs = now - plan.wakeTargetNs;
            m_heavyCooldown.store(12, std::memory_order_relaxed);
            if (overNs >= 1'500'000LL && overNs <= 80'000'000LL) {
                m_overrunCnt++;
                if (cfg.debugLog.load(std::memory_order_relaxed)) {
                    static int64_t s_lastOverALogNs = 0;
                    static int     s_suppressedOverA = 0;
                    if (now - s_lastOverALogNs >= 2'000'000'000LL) {
                        s_lastOverALogNs = now;
                        log::warn("BMI: FRAME OVERRUN +{:.2f}ms [sleepOver={:.2f} glGap={:.2f} draw={:.2f} sync={:.2f} preSwap={:.2f} swap={:.2f}]ms (suppressed={})",
                            static_cast<double>(overNs) / 1e6,
                            static_cast<double>(m_lastSleepOverNs) / 1e6,
                            static_cast<double>(m_glGapNs) / 1e6,
                            static_cast<double>(m_drawNs) / 1e6,
                            static_cast<double>(m_syncNs) / 1e6,
                            static_cast<double>(m_preSwapNs) / 1e6,
                            static_cast<double>(m_swapNs) / 1e6,
                            s_suppressedOverA);
                        s_suppressedOverA = 0;
                    } else {
                        s_suppressedOverA++;
                    }
                }
            }

            if (now >= plan.targetLatchNs - 300'000LL) {
                int64_t T = plan.periodNs;
                int64_t kNext = static_cast<int64_t>(std::ceil(
                    static_cast<double>(now + 300'000LL - plan.targetLatchNs) / static_cast<double>(T)
                ));
                int64_t nextLatchNs = plan.targetLatchNs + kNext * T;
                int64_t nextWakeNs  = nextLatchNs - plan.leadNs;
                // Heavy-Load Passthrough: if drawScene itself was heavy, skip alignment sleep
                // so GLThread immediately starts the next frame instead of piling on extra delay
                bool heavyDraw = (m_drawNs >= (T * 75) / 100);
                if (!heavyDraw && nextWakeNs > now) {
                    bmi::clock::sleepUntilMonotonicNs(nextWakeNs, spinMargin);
                    int64_t actualWakeNs = bmi::clock::nowMonotonicNs();
                    m_lastSleepOverNs = (actualWakeNs > nextWakeNs) ? (actualWakeNs - nextWakeNs) : 0;
                    m_lastWakeNs      = actualWakeNs;
                    m_anchor.commitWakeTarget(nextLatchNs);
                    return;
                }
                plan.targetLatchNs = nextLatchNs;
            }
            m_lastWakeNs      = now;
            m_lastSleepOverNs = 0;
            m_anchor.commitWakeTarget(plan.targetLatchNs);
            return;
        }

        int32_t cd = m_heavyCooldown.load(std::memory_order_relaxed);
        if (cd > 0) m_heavyCooldown.store(cd - 1, std::memory_order_relaxed);

        bmi::clock::sleepUntilMonotonicNs(plan.wakeTargetNs, spinMargin);
        int64_t actualWakeNs = bmi::clock::nowMonotonicNs();
        m_lastSleepOverNs = (actualWakeNs > plan.wakeTargetNs) ? (actualWakeNs - plan.wakeTargetNs) : 0;
        m_lastWakeNs      = actualWakeNs;
        m_anchor.commitWakeTarget(plan.targetLatchNs);
        return;
    }

    // Mode B: Fixed-FPS post-swap timer (custom FPS != Hz, Anchor OFF/Paused, or EGL fallback)
    m_anchor.onTimerReset();
    if (m_nextFixedFrameNs <= 0 || now >= m_nextFixedFrameNs) {
        int64_t overNs  = (m_nextFixedFrameNs > 0) ? (now - m_nextFixedFrameNs) : 0;
        bool wasOverrun = (m_nextFixedFrameNs > 0 && now >= m_nextFixedFrameNs);
        m_nextFixedFrameNs = now + baseNs;
        if (wasOverrun) {
            m_heavyCooldown.store(12, std::memory_order_relaxed);
            if (overNs >= 1'500'000LL && overNs <= 80'000'000LL) {
                m_overrunCnt++;
                if (cfg.debugLog.load(std::memory_order_relaxed)) {
                    static int64_t s_lastOverBLogNs = 0;
                    static int     s_suppressedOverB = 0;
                    if (now - s_lastOverBLogNs >= 2'000'000'000LL) {
                        s_lastOverBLogNs = now;
                        log::warn("BMI: FRAME OVERRUN +{:.2f}ms [sleepOver={:.2f} glGap={:.2f} draw={:.2f} sync={:.2f} preSwap={:.2f} swap={:.2f}]ms (suppressed={})",
                            static_cast<double>(overNs) / 1e6,
                            static_cast<double>(m_lastSleepOverNs) / 1e6,
                            static_cast<double>(m_glGapNs) / 1e6,
                            static_cast<double>(m_drawNs) / 1e6,
                            static_cast<double>(m_syncNs) / 1e6,
                            static_cast<double>(m_preSwapNs) / 1e6,
                            static_cast<double>(m_swapNs) / 1e6,
                            s_suppressedOverB);
                        s_suppressedOverB = 0;
                    } else {
                        s_suppressedOverB++;
                    }
                }
            }
        }
        m_lastWakeNs      = now;
        m_lastSleepOverNs = 0;
    } else {
        int32_t cd = m_heavyCooldown.load(std::memory_order_relaxed);
        if (cd > 0) m_heavyCooldown.store(cd - 1, std::memory_order_relaxed);

        int64_t targetWakeNs = m_nextFixedFrameNs;
        bmi::clock::sleepUntilMonotonicNs(targetWakeNs, spinMargin);
        int64_t actualWakeNs = bmi::clock::nowMonotonicNs();
        m_lastSleepOverNs = (actualWakeNs > targetWakeNs) ? (actualWakeNs - targetWakeNs) : 0;
        m_lastWakeNs      = actualWakeNs;
        m_nextFixedFrameNs += baseNs;
    }
}

void FramePacer::publishSnapshot() {
    auto& disp = DisplayMonitor::get();
    auto  anc  = m_anchor.telemetry();
    SyncSnapshot snap{
        .hwHz         = disp.hzBucket(),
        .eglHzSource  = disp.usingEglSource(),
        .a2pMs        = anc.a2pMs,
        .l2pMs        = anc.l2pMs,
        .waitMs       = anc.waitMs,
        .workMs       = anc.workMs,
        .phaseErrMs   = anc.phaseErrMs,
        .latchMissCnt = anc.latchMissCnt,
        .overrunCnt   = m_overrunCnt,
        .drainCnt     = anc.drainCnt,
        .anchorActive = anc.locked
    };
    std::lock_guard<std::mutex> lock(m_snapMutex);
    m_snapshot = snap;
}

SyncSnapshot FramePacer::snapshot() const {
    std::lock_guard<std::mutex> lock(m_snapMutex);
    return m_snapshot;
}

} // namespace bmi::sync
