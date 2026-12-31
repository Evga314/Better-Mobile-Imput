// Hardware VSync Anchor overview:
// Uses EGL_ANDROID_get_frame_timestamps (latch/present/renderComplete) to schedule each
// frame wakeup at: nextLatch - (emaWork + safetyMargin), keeping SurfaceFlinger's queue
// at minimum depth (~1 frame instead of 2-3) without requiring root.

#include "vsync_anchor.hpp"
#include "../bench/live_runner.hpp"
#include "../core/clock.hpp"
#include "../core/config.hpp"
#include "../core/limits.hpp"
#include "../platform/android/egl_hooks.hpp"
#include <Geode/Geode.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace geode::prelude;

namespace bmi::sync {

void VsyncAnchor::resetPhaseOnly() {
    m_anchorLatchNs     = 0;
    m_lastTargetLatchNs = 0;
    m_emaWaitMs         = -1.0;
    m_prevWaitMs        = -1.0;
    m_lastPhaseErrMs    = 0.0;
    m_drainCooldown     = 0;
    m_extraDrainSlots   = 0;
    m_desyncStreak      = 0;
    m_noTimestampStreak = 0;
    m_hasRealLatch      = false;
}

void VsyncAnchor::setRuntimeOnce(bmi::core::RuntimeState state, int reasonTag, int detailTag, std::string reason) {
    if (m_lastRtReasonTag == reasonTag && m_lastRtDetailTag == detailTag) return;
    m_lastRtReasonTag = reasonTag;
    m_lastRtDetailTag = detailTag;
    bmi::core::StatusRegistry::get().setRuntime(
        bmi::core::SubsystemId::VsyncAnchor,
        state,
        std::move(reason)
    );
}

void VsyncAnchor::disengage(bmi::core::RuntimeState state, int reasonTag, std::string reason) {
    m_active    = false;
    m_emaWorkMs = 1.20;
    if (!m_everGotTimestamp) {
        m_firstProbeNs = 0;
    }
    resetPhaseOnly();
    if (!m_watchdogTripped) {
        setRuntimeOnce(state, reasonTag, 0, std::move(reason));
    }
}

void VsyncAnchor::onSurfaceChanged() {
    m_frameCount        = 0;
    m_lastEvalFrameId   = 0;
    m_hwPeriodNs        = 0;
    m_currentHz         = 0;
    m_firstProbeNs      = 0;
    m_emaWorkMs         = 1.20;
    m_lastA2pMs         = 0.0;
    m_lastL2pMs         = 0.0;
    m_enabledOnSurf     = false;
    m_everGotTimestamp  = false;
    m_active            = false;
    m_watchdogTripped   = false;
    m_lastRtReasonTag   = -1;
    m_lastRtDetailTag   = -1;
    resetPhaseOnly();
}

void VsyncAnchor::onTimerReset() {
    m_lastTargetLatchNs = 0;
}

void VsyncAnchor::onDisplayModeChanged(int64_t newPeriodNs, int newHz, int64_t deadlineHintNs) {
    m_hwPeriodNs      = newPeriodNs;
    m_currentHz       = newHz;
    m_emaWorkMs       = 1.20;
    m_lastRtReasonTag = -1;
    m_lastRtDetailTag = -1;
    resetPhaseOnly();
    m_anchorLatchNs   = (deadlineHintNs > 0) ? deadlineHintNs : 0;
}

int VsyncAnchor::updatePlayLayerActivity(bool nowInActiveLevel) {
    int drifted = 0;
    if (nowInActiveLevel && !m_inActiveLevel) {
        m_desyncStreak      = 0;
        m_levelDesyncFrames = 0;
    } else if (!nowInActiveLevel && m_inActiveLevel) {
        drifted = m_levelDesyncFrames;
        m_levelDesyncFrames = 0;
        m_desyncStreak      = 0;
    }
    m_inActiveLevel = nowInActiveLevel;
    return drifted;
}

void VsyncAnchor::updateBeforeSwap(
    EGLDisplay dpy,
    EGLSurface surf,
    const DisplayUpdate& disp,
    int64_t lastWakeNs,
    int32_t heavyCooldown
) {
    auto& egl    = bmi::platform::getEglApi();
    auto& status = bmi::core::StatusRegistry::get();
    auto& cfg    = bmi::core::Config::get();

    if (m_watchdogTripped) {
        m_active = false;
        return;
    }

    if (!egl.hasTimestamps || dpy == EGL_NO_DISPLAY || surf == EGL_NO_SURFACE) {
        m_active = false;
        return;
    }

    if (disp.valid) {
        if (disp.modeChanged || m_hwPeriodNs <= 0) {
            onDisplayModeChanged(disp.periodNs, disp.hzBucket, disp.deadlineHintNs);
        } else {
            m_hwPeriodNs = disp.periodNs;
            m_currentHz  = disp.hzBucket;
        }
    }

    if (!cfg.enableFpsLimit.load(std::memory_order_relaxed)) {
        if (m_active || m_lastRtReasonTag != 10) {
            disengage(bmi::core::RuntimeState::Off, 10, "Post-Swap FPS Limiter is OFF");
        }
        return;
    }
    if (!cfg.vsyncAnchor.load(std::memory_order_relaxed)) {
        if (m_active || m_lastRtReasonTag != 11) {
            disengage(bmi::core::RuntimeState::Off, 11, "Disabled by user");
        }
        return;
    }
    if (!cfg.disableVsync.load(std::memory_order_relaxed)) {
        if (m_active || m_lastRtReasonTag != 12) {
            disengage(bmi::core::RuntimeState::Paused, 12, "Paused: Disable VSync is OFF");
        }
        return;
    }
    if (m_hwPeriodNs <= 0) {
        if (m_active || m_lastRtReasonTag != 13) {
            disengage(bmi::core::RuntimeState::Recovering, 13, "Waiting for display refresh period");
        }
        return;
    }

    int64_t fps = cfg.targetFps.load(std::memory_order_relaxed);
    if (fps > 0) {
        int64_t targetPeriodNs = static_cast<int64_t>(std::llround(1e9 / static_cast<double>(fps)));
        int64_t diffNs = std::llabs(m_hwPeriodNs - targetPeriodNs);
        if (diffNs > (m_hwPeriodNs / 20)) {
            int detailKey = static_cast<int>((fps << 12) ^ m_currentHz);
            if (m_active || m_lastRtReasonTag != 14 || m_lastRtDetailTag != detailKey) {
                m_active    = false;
                m_emaWorkMs = 1.20;
                if (!m_everGotTimestamp) m_firstProbeNs = 0;
                resetPhaseOnly();
                if (!m_watchdogTripped) {
                    setRuntimeOnce(
                        bmi::core::RuntimeState::Paused, 14, detailKey,
                        "Paused: Target FPS (" + std::to_string(fps) + ") != display (" + std::to_string(m_currentHz) + " Hz)"
                    );
                }
            }
            return;
        }
    }

    if (!m_enabledOnSurf) {
        m_enabledOnSurf = true;
        if (egl.surfaceAttrib(dpy, surf, EGL_TIMESTAMPS_ANDROID, EGL_TRUE) != EGL_TRUE) {
            m_watchdogTripped = true;
            m_active = false;
            status.setBoth(
                bmi::core::SubsystemId::VsyncAnchor,
                bmi::core::Capability::Unsupported, "eglSurfaceAttrib(EGL_TIMESTAMPS_ANDROID) failed",
                bmi::core::RuntimeState::Off, "Using fixed-FPS fallback"
            );
            return;
        }
    }

    m_active = true;
    if (m_firstProbeNs == 0) {
        m_firstProbeNs = bmi::clock::nowMonotonicNs();
    }
    if (!m_hasRealLatch && (m_lastRtReasonTag != 20 || m_lastRtDetailTag != m_currentHz)) {
        setRuntimeOnce(
            bmi::core::RuntimeState::Recovering, 20, m_currentHz,
            "Acquiring VSync phase (" + std::to_string(m_currentHz) + " Hz)"
        );
    }

    uint64_t nextId = 0;
    if (egl.getNextFrameId(dpy, surf, &nextId) == EGL_TRUE) {
        size_t slot = static_cast<size_t>(m_frameCount & kRingMask);
        m_frameIds[slot]    = nextId;
        m_frameWakeNs[slot] = lastWakeNs;
        m_frameCount++;
    }

    if (m_frameCount < 4) return;

    // Scan lag 3..7 strictly for frames NEWER than m_lastEvalFrameId (fixes CRIT-2)
    const EGLint fNames[3] = {
        EGL_RENDERING_COMPLETE_TIME_ANDROID,
        EGL_COMPOSITION_LATCH_TIME_ANDROID,
        EGL_DISPLAY_PRESENT_TIME_ANDROID
    };

    uint64_t evalId     = 0;
    int64_t  evalWakeNs = 0;
    int64_t  acqNs = -1, latchNs = -1, presNs = -1;

    for (uint64_t lag = 3; lag <= 7; ++lag) {
        if (m_frameCount <= lag) break;
        size_t slot  = static_cast<size_t>((m_frameCount - lag) & kRingMask);
        uint64_t fid = m_frameIds[slot];
        if (fid == 0 || fid <= m_lastEvalFrameId) continue;

        int64_t vals[3] = {
            EGL_TIMESTAMP_INVALID_ANDROID,
            EGL_TIMESTAMP_INVALID_ANDROID,
            EGL_TIMESTAMP_INVALID_ANDROID
        };
        if (egl.getFrameTimestamps(dpy, surf, fid, 3, fNames, vals) == EGL_TRUE) {
            if (vals[0] > 0 && vals[1] > 0 && vals[2] > 0 &&
                vals[1] >= vals[0] && vals[2] >= vals[1]) {
                evalId     = fid;
                evalWakeNs = m_frameWakeNs[slot];
                acqNs      = vals[0];
                latchNs    = vals[1];
                presNs     = vals[2];
                break;
            }
        }
    }

    if (evalId == 0) {
        m_noTimestampStreak++;
        int64_t nowNs = bmi::clock::nowMonotonicNs();
        if (!m_everGotTimestamp) {
            // Startup watchdog: trip ONLY if zero valid timestamps EVER arrived over >= 60 frames AND >= 1.5s
            if (m_noTimestampStreak >= bmi::limits::kWatchdogMinFrames &&
                (nowNs - m_firstProbeNs) >= bmi::limits::kWatchdogMinNs) {
                m_watchdogTripped = true;
                m_active          = false;
                m_hasRealLatch    = false;
                status.setBoth(
                    bmi::core::SubsystemId::VsyncAnchor,
                    bmi::core::Capability::Unsupported,
                    "GPU driver returned no valid EGL frame timestamps during startup probe",
                    bmi::core::RuntimeState::Off,
                    "Using fixed-FPS fallback"
                );
                if (!m_watchdogWarned) {
                    m_watchdogWarned = true;
                    status.pushDeferredWarning(
                        "BMI: Hardware VSync Anchor disabled (unsupported by GPU driver); using fixed FPS pacer"
                    );
                }
            }
        } else if (m_hasRealLatch && m_noTimestampStreak >= 20) {
            // Driver previously worked -> transient freeze/load spike: recover phase without killing capability
            resetPhaseOnly();
            setRuntimeOnce(
                bmi::core::RuntimeState::Recovering, 21, 0,
                "Re-acquiring VSync phase after frame stall"
            );
        }
        return;
    }

    m_noTimestampStreak = 0;
    m_everGotTimestamp  = true;
    m_lastEvalFrameId   = evalId;

    int64_t T       = m_hwPeriodNs;
    double periodMs = static_cast<double>(T) / 1e6;

    // Lock anchor to live SurfaceFlinger hardware latch timestamps (EMA alpha = 0.30)
    if (!m_hasRealLatch || m_anchorLatchNs <= 0) {
        m_anchorLatchNs   = latchNs;
        m_hasRealLatch    = true;
        m_lastPhaseErrMs  = 0.0;
        m_lastRtReasonTag = 30;
        m_lastRtDetailTag = m_currentHz;

        char rtBuf[96];
        std::snprintf(rtBuf, sizeof(rtBuf), "Locked to %d Hz (%.3f ms)", m_currentHz, periodMs);
        status.setBoth(
            bmi::core::SubsystemId::VsyncAnchor,
            bmi::core::Capability::Supported, "EGL_ANDROID_get_frame_timestamps active",
            bmi::core::RuntimeState::Active, rtBuf
        );
    } else {
        int64_t kNear = static_cast<int64_t>(std::llround(
            static_cast<double>(latchNs - m_anchorLatchNs) / static_cast<double>(T)
        ));
        if (std::llabs(kNear) > 30) {
            // Long gap (background resume / stall) -> re-lock phase cleanly instead of extrapolating
            m_anchorLatchNs  = latchNs;
            m_lastPhaseErrMs = 0.0;
            m_emaWaitMs      = -1.0;
            m_prevWaitMs     = -1.0;
        } else {
            int64_t predLatchNs = m_anchorLatchNs + kNear * T;
            int64_t phaseErrNs  = latchNs - predLatchNs;
            m_anchorLatchNs     = predLatchNs + (phaseErrNs * 3) / 10;
            m_lastPhaseErrMs    = static_cast<double>(phaseErrNs) / 1e6;
        }
    }

    // End-to-end CPU+GPU work EMA (wake -> rendering complete)
    double workMs = -1.0;
    if (evalWakeNs > 0 && acqNs > evalWakeNs) {
        workMs = static_cast<double>(acqNs - evalWakeNs) / 1e6;
        if (workMs >= 0.2 && workMs <= periodMs * 2.0) {
            if (bmi::bench::LiveRunner::isRecordingWorkFast()) {
                bmi::bench::LiveRunner::get().onAnchorWorkSample(workMs);
            }
            double clampedW = std::min(workMs, periodMs);
            double alphaW   = (clampedW > m_emaWorkMs)
                ? 0.25
                : ((clampedW < periodMs * 0.65) ? 0.15 : 0.10);
            m_emaWorkMs     = m_emaWorkMs * (1.0 - alphaW) + clampedW * alphaW;
        }
    }

    double waitMs = static_cast<double>(latchNs - acqNs) / 1e6;
    double a2pMs  = static_cast<double>(presNs - acqNs) / 1e6;
    double l2pMs  = static_cast<double>(presNs - latchNs) / 1e6;
    m_lastA2pMs   = a2pMs;
    m_lastL2pMs   = l2pMs;

    if (waitMs < 0.0 || waitMs > periodMs * 3.0) return;

    if (m_emaWaitMs < 0.0) m_emaWaitMs = waitMs;
    else m_emaWaitMs = m_emaWaitMs * 0.70 + waitMs * 0.30;

    // Heavy-load guard: avoid triggering false BufferQueue drains or LatchMisses
    // when heavy levels naturally exceed the frame budget (prevents double-penalty stutters)
    const bool normalWork = (workMs < 0.0 || workMs < periodMs * 0.82);
    const bool heavyLoad  = (heavyCooldown > 0) || !normalWork || (m_emaWorkMs >= periodMs * 0.88);
    static int64_t s_lastDrainLogNs = 0;
    static int64_t s_lastMissLogNs  = 0;
    static int     s_suppressedMiss = 0;

    // One-slot BufferQueue drain guard (light/normal load only)
    if (m_drainCooldown > 0) {
        m_drainCooldown--;
    } else if (!heavyLoad && waitMs > periodMs + 0.35 && m_emaWaitMs > periodMs + 0.35) {
        m_extraDrainSlots = 1;
        m_drainCooldown   = 10;
        m_drainCnt++;
        if (cfg.debugLog.load(std::memory_order_relaxed)) {
            int64_t logNow = bmi::clock::nowMonotonicNs();
            if (logNow - s_lastDrainLogNs >= 2'000'000'000LL) {
                s_lastDrainLogNs = logNow;
                log::info("BMI: Queue drain (1 slot) triggered (wait={:.2f}ms ema={:.2f}ms)", waitMs, m_emaWaitMs);
            }
        }
    }

    // Sustained sync-drift detector (active unpaused PlayLayer only)
    if (m_inActiveLevel && m_frameCount >= 30 &&
        !heavyLoad && m_drainCooldown == 0 &&
        waitMs > periodMs * 0.85) {
        if (++m_desyncStreak >= 8) m_levelDesyncFrames++;
    } else {
        m_desyncStreak = 0;
    }

    double marginMs = std::clamp(
        bmi::limits::clampVsyncMarginMs(cfg.vsyncMarginMs.load(std::memory_order_relaxed)),
        bmi::limits::kVsyncMarginMinMs,
        periodMs * 0.75
    );
    double prevLowThresh = std::min(marginMs + 1.2, periodMs * 0.65);
    const bool genuineMiss = (heavyCooldown == 0) && (workMs < 0.0 || workMs < periodMs * 0.90);
    if (genuineMiss && m_frameCount >= 15 && m_prevWaitMs > 0.0 && m_prevWaitMs < prevLowThresh && waitMs > periodMs * 0.85) {
        m_latchMissCnt++;
        if (cfg.debugLog.load(std::memory_order_relaxed)) {
            int64_t logNow = bmi::clock::nowMonotonicNs();
            if (logNow - s_lastMissLogNs >= 2'000'000'000LL) {
                s_lastMissLogNs = logNow;
                log::warn("BMI: LATCH MISS (prevWait={:.2f}ms -> wait={:.2f}ms, a2p={:.2f}ms, work={:.2f}ms, phaseErr={:+.2f}ms, suppressed={})",
                    m_prevWaitMs, waitMs, a2pMs, m_emaWorkMs, m_lastPhaseErrMs, s_suppressedMiss);
                s_suppressedMiss = 0;
            } else {
                s_suppressedMiss++;
            }
        }
    }
    m_prevWaitMs = waitMs;

    if (cfg.debugLog.load(std::memory_order_relaxed)) {
        int64_t now = bmi::clock::nowMonotonicNs();
        if (now - m_lastLogNs > 8'000'000'000LL) {
            m_lastLogNs = now;
            log::info("BMI: Sync status: {}Hz a2p={:.2f}ms l2p={:.2f}ms wait={:.2f}ms(tgt={:.2f}) work={:.2f}ms phaseErr={:+.2f}ms",
                m_currentHz, a2pMs, l2pMs, m_emaWaitMs, marginMs, m_emaWorkMs, m_lastPhaseErrMs);
        }
    }
}

AnchorWakePlan VsyncAnchor::computeWakePlan(int64_t nowNs, double marginMs) {
    AnchorWakePlan plan{};
    if (!isLocked()) return plan;

    int64_t T       = m_hwPeriodNs;
    double periodMs = static_cast<double>(T) / 1e6;
    double clampedM = std::clamp(marginMs, bmi::limits::kVsyncMarginMinMs, periodMs * 0.75);

    int64_t leadNs  = static_cast<int64_t>((m_emaWorkMs + clampedM) * 1'000'000.0);
    leadNs = std::clamp<int64_t>(leadNs, 100'000LL, T - 150'000LL);

    int slotStep      = 1 + m_extraDrainSlots;
    m_extraDrainSlots = 0;

    int64_t minLatchNs = (m_lastTargetLatchNs > 0)
        ? (m_lastTargetLatchNs + static_cast<int64_t>(slotStep) * T - (T / 2))
        : (nowNs + leadNs);

    int64_t kMin = static_cast<int64_t>(std::ceil(
        static_cast<double>(minLatchNs - m_anchorLatchNs) / static_cast<double>(T)
    ));
    int64_t targetLatchNs = m_anchorLatchNs + kMin * T;
    int64_t wakeTargetNs  = targetLatchNs - leadNs;

    plan.useAnchor     = true;
    plan.targetLatchNs = targetLatchNs;
    plan.wakeTargetNs  = wakeTargetNs;
    plan.periodNs      = T;
    plan.leadNs        = leadNs;
    return plan;
}

AnchorTelemetry VsyncAnchor::telemetry() const {
    return AnchorTelemetry{
        .locked       = isLocked(),
        .a2pMs        = m_lastA2pMs,
        .l2pMs        = m_lastL2pMs,
        .waitMs       = (m_emaWaitMs >= 0.0) ? m_emaWaitMs : 0.0,
        .workMs       = m_emaWorkMs,
        .phaseErrMs   = m_lastPhaseErrMs,
        .latchMissCnt = m_latchMissCnt,
        .drainCnt     = m_drainCnt
    };
}

} // namespace bmi::sync
