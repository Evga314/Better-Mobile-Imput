// AndroidSimClock overview:
// Anchors CBF sub-tick evaluation to CLOCK_MONOTONIC + game step remainder:
//   targetEnd = t_frame - extraWall - 0.5 * stepWallDur - inputWindowMs
// Total game-to-wall scale (Timewarp * Speedhack) is measured directly per frame from:
//   - CCScheduler::update (Priority::First) / CCDirector::getDeltaTime() -> raw pre-speedhack dt
//   - GJBaseGameLayer::update (Priority::First) -> unquantized post-speedhack/timewarp dt
//     captured BEFORE external TPS bypass hooks quantize dt into integer steps.
// When a Custom TPS mod hides its sub-tick remainder outside PlayLayer::m_extraDelta,
// the exact per-frame remainder delta (unquantizedDt - modifiedDelta) is tracked across
// all frames (including skipped 0-step frames) so phase stays locked without drift.

#include "sim_clock.hpp"
#include "custom_tps.hpp"
#include "../bench/trace_collector.hpp"
#include "../core/config.hpp"
#include "../core/limits.hpp"
#include "../core/status.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace bmi::physics {

namespace {
constexpr double kSmallestFloat = std::numeric_limits<float>::min();
constexpr PlayerButtonCommand kEmptyInput{
    .m_button    = PlayerButton::Jump,
    .m_isPush    = false,
    .m_isPlayer2 = false,
    .m_timestamp = 0
};
} // namespace

AndroidSimClock& AndroidSimClock::get() {
    static AndroidSimClock inst;
    return inst;
}

void AndroidSimClock::reset() {
    m_simClock       = 0.0;
    m_rawUpdateDt    = 0.0;
    m_hasUpdateDt    = false;
    m_gmdCalledFrame = true;
    m_lastInputQuant = false;
    m_quantStreak    = 0;
    m_diagFrames     = 0;
    if (m_resyncCountRun >= 5) {
        m_pendingResyncCnt = std::max(m_pendingResyncCnt, m_resyncCountRun);
    }
    m_resyncCountRun = 0;
    m_totalScale     = 1.0;
    m_hasValidScale  = false;
    m_epoch          = ClockEpoch{};
    m_estExtraDelta  = 0.0;
    m_prevPlExtra    = 0.0;
    m_hasPrevPlExtra = false;
    m_useHiddenExtra = false;
    m_extraInit      = false;
}

void AndroidSimClock::onSchedulerUpdate(double rawDt) {
    // Prefer CCDirector::getDeltaTime() (m_fDeltaTime set before CCScheduler::update),
    // falling back to the Priority::First dt argument.
    double dirDt = 0.0;
    if (auto* dir = CCDirector::sharedDirector()) {
        dirDt = static_cast<double>(dir->getDeltaTime());
    }
    m_argFrameDt = rawDt;
    m_rawFrameDt = (dirDt > 1e-6) ? dirDt : rawDt;
}

void AndroidSimClock::onGameUpdate(GJBaseGameLayer* gbl, double rawUpdateDt) {
    PlayLayer* pl = PlayLayer::get();
    if (!pl || gbl != static_cast<GJBaseGameLayer*>(pl)) {
        return;
    }

    // If the previous frame had a valid PlayLayer::update but Eclipse TPS bypass skipped
    // getModifiedDelta altogether (0-step slow-motion frame), fold its unquantized game dt
    // into our hidden remainder accumulator.
    if (m_hasUpdateDt && !m_gmdCalledFrame && m_useHiddenExtra && m_extraInit &&
        !pl->m_playerDied && !pl->m_isPaused && m_rawUpdateDt > 0.0 && m_rawUpdateDt <= 2.0) {
        m_estExtraDelta = std::clamp(m_estExtraDelta + m_rawUpdateDt, 0.0, m_lastStepGameDt);
    }

    m_rawUpdateDt    = rawUpdateDt;
    m_hasUpdateDt    = (rawUpdateDt > 0.0);
    m_gmdCalledFrame = false;
}

void AndroidSimClock::onGetModifiedDelta(
    PlayLayer* pl,
    double rawGameDt,
    double modifiedDelta,
    float timewarp,
    bool cbfDisabled
) {
    m_gmdCalledFrame = true;
    m_lastRawGameDt  = rawGameDt;

    if (cbfDisabled || !pl || pl->m_playerDied || pl->m_isPaused) {
        return;
    }

    const double tw = std::max(0.01, static_cast<double>(timewarp));
    double schedScale = 1.0;
    if (auto* dir = CCDirector::sharedDirector()) {
        if (auto* sched = dir->getScheduler()) {
            schedScale = static_cast<double>(sched->getTimeScale());
        }
    }
    if (schedScale <= 1e-4) schedScale = tw;

    // Prefer the unquantized dt captured at GJBaseGameLayer::update (Priority::First)
    // before any external TPS Bypass hook quantizes it into integer steps.
    const double candidateGameDt = (m_hasUpdateDt && m_rawUpdateDt > 1e-6) ? m_rawUpdateDt : rawGameDt;
    const double curExtra        = static_cast<double>(pl->m_extraDelta);

    // Detect if even candidateGameDt was already quantized into an exact multiple of 1/TPS.
    // Require 4 consecutive frames within 1 us (float32 equality) so a single high-TPS frame
    // whose unquantized dt happens to land near N/TPS can never trigger a false scale reset.
    const bool frameExactMatch =
        (curExtra <= 1e-7) &&
        (modifiedDelta > 1e-6) &&
        (std::abs(candidateGameDt - modifiedDelta) <= 1e-6);
    if (frameExactMatch) {
        if (m_quantStreak < 8) m_quantStreak++;
    } else {
        m_quantStreak = 0;
    }
    const bool inputAlreadyQuantized = (m_quantStreak >= 4);
    m_lastInputQuant = inputAlreadyQuantized;

    // 1. Exact per-frame totalScale (Timewarp * any Speedhack) on Frame 0.
    double measuredScale = m_hasValidScale ? m_totalScale : schedScale;
    if (!inputAlreadyQuantized) {
        if (m_rawFrameDt >= 0.0005 && m_rawFrameDt <= 0.055 &&
            candidateGameDt >= 0.00005 && candidateGameDt <= 2.0) {
            const double ratio = candidateGameDt / m_rawFrameDt;
            if (ratio >= 0.01 && ratio <= 50.0) {
                if (std::abs(ratio - schedScale) <= 1e-3 * std::max(1.0, schedScale)) {
                    measuredScale = schedScale;
                } else if (std::abs(ratio - 1.0) <= 1e-4) {
                    measuredScale = 1.0;
                } else {
                    measuredScale = ratio;
                }
                m_hasValidScale = true;
            }
        } else if (!m_hasValidScale) {
            measuredScale = schedScale;
        }
    } else {
        // Defensive fallback when input was already quantized before GJBaseGameLayer::update:
        // trust CCScheduler::getTimeScale() cleanly (zero per-frame scaleChanged spam).
        measuredScale   = schedScale;
        m_hasValidScale = true;
    }
    m_totalScale = std::max(1e-4, measuredScale);

    // 2. Step game-duration estimate (upper bound for hidden accumulator tracking)
    double tps = CustomTpsTracker::get().effectiveTps();
    if (tps >= 30.0 && tps <= 10000.0) {
        m_lastStepGameDt = std::min(1.0, tw) / tps;
    }

    // 3. Track PlayLayer::m_extraDelta (vanilla) or hidden TPS-bypass remainder (Eclipse/etc.).
    const double unquantizedGameDt = inputAlreadyQuantized
        ? (m_rawFrameDt * m_totalScale)
        : candidateGameDt;
    const double dRem = unquantizedGameDt - modifiedDelta;

    // Distinguish real vanilla PlayLayer::m_extraDelta tracking from float32 rounding dust
    // (~1e-10 s/frame) left behind when an external TPS bypass hides its own accumulator.
    if (inputAlreadyQuantized) {
        m_useHiddenExtra = true;
    } else if (!m_hasPrevPlExtra) {
        if (std::abs(curExtra) > 2e-5) {
            m_useHiddenExtra = false;
        } else if (std::abs(dRem) > 2e-5) {
            m_useHiddenExtra = true;
        }
    } else {
        const double dPl    = curExtra - m_prevPlExtra;
        const double absRem = std::abs(dRem);
        const double absPl  = std::abs(dPl);
        if (absRem > 2e-5) {
            if (absPl > 1e-5 && std::abs(dPl - dRem) <= std::max(2e-5, 0.25 * absRem)) {
                m_useHiddenExtra = false;
            } else if (absPl < 1e-5) {
                m_useHiddenExtra = true;
            }
        } else if (absPl > 5e-5) {
            m_useHiddenExtra = false;
        }
    }
    m_prevPlExtra    = curExtra;
    m_hasPrevPlExtra = true;

    if (!m_useHiddenExtra) {
        m_estExtraDelta = curExtra;
        m_extraInit     = true;
    } else {
        if (!m_extraInit) {
            m_estExtraDelta = 0.5 * m_lastStepGameDt;
            m_extraInit     = true;
        } else if (unquantizedGameDt > 0.0 && m_rawFrameDt <= 0.055 && unquantizedGameDt <= 2.0) {
            m_estExtraDelta = std::clamp(m_estExtraDelta + dRem, 0.0, m_lastStepGameDt);
        }
    }
}

void AndroidSimClock::inspectTimestampGranularity(double tsSec) {
    if (m_tsVerified || tsSec <= 0.0 || m_syntheticActive.load(std::memory_order_acquire)) {
        return;
    }

    double ms   = tsSec * 1000.0;
    double frac = std::abs(ms - std::round(ms));
    if (frac > 1e-3) m_subMsSamples++;

    if (++m_tsSamples >= 8) {
        m_tsVerified = true;
        auto& status = bmi::core::StatusRegistry::get();
        int api = status.apiLevel();
        if (m_subMsSamples >= 2) {
            status.setCapability(
                bmi::core::SubsystemId::TouchTimestamps,
                bmi::core::Capability::Supported,
                "Verified sub-ms kernel timestamps (API " + std::to_string(api) + ")"
            );
        } else {
            status.setCapability(
                bmi::core::SubsystemId::TouchTimestamps,
                bmi::core::Capability::Limited,
                "1ms quantized touch timestamps observed (API " + std::to_string(api) + ")"
            );
        }
    }
}

bool AndroidSimClock::tryBuildStepQueue(
    PlayLayer* pl,
    int stepCount,
    double modifiedDelta,
    float timewarp,
    double currentFrameTime,
    double& lastFrameTime,
    bool& firstFrame,
    bool& skipUpdate,
    std::vector<PlayerButtonCommand>& inputVector,
    std::deque<Step>& stepQueue
) {
    auto& cfg = bmi::core::Config::get();
    if (!cfg.precisionFix.load(std::memory_order_relaxed) || modifiedDelta <= 0.0 || !pl || stepCount <= 0) {
        return false;
    }

    static double androidFactor = []() {
        VersionInfo ver = geode::Loader::get()->getVersion();
        return (ver.getMajor() == 5 && ver.getMinor() <= 3) ? 1000.0 : 1.0;
    }();

    const double tw = std::max(0.01, static_cast<double>(timewarp));
    double totalScale = m_totalScale;
    if (!m_hasValidScale) {
        double schedScale = static_cast<double>(CCDirector::sharedDirector()->getScheduler()->getTimeScale());
        totalScale = (schedScale > 1e-4) ? schedScale : tw;
        m_totalScale = totalScale;
    }

    const double inputWindowSec = bmi::limits::clampInputWindowMs(
        cfg.inputWindowMs.load(std::memory_order_relaxed)
    ) / 1000.0;
    const double effTps = CustomTpsTracker::get().effectiveTps();
    const double stepGameDt = modifiedDelta / static_cast<double>(stepCount);
    m_lastStepGameDt        = stepGameDt;
    if (m_useHiddenExtra) {
        m_estExtraDelta = std::clamp(m_estExtraDelta, 0.0, stepGameDt);
    }

    const bool epochChanged = !firstFrame && (
        !m_epoch.valid ||
        (pl != m_epoch.pl) ||
        (std::abs(totalScale - m_epoch.totalScale) > 1e-3 * std::max(1.0, m_epoch.totalScale)) ||
        (std::abs(effTps - m_epoch.effectiveTps) > 0.005) ||
        (std::abs(inputWindowSec - m_epoch.inputWindowSec) > 1e-6) ||
        (m_useHiddenExtra != m_epoch.useHiddenExtra)
    );
    m_epoch = ClockEpoch{pl, totalScale, effTps, inputWindowSec, m_useHiddenExtra, true};

    const double curExtra    = m_useHiddenExtra ? m_estExtraDelta : static_cast<double>(pl->m_extraDelta);
    const double wallCovered = modifiedDelta / totalScale;
    const double stepWallDur = wallCovered / static_cast<double>(stepCount);
    const double extraWall   = curExtra / totalScale;
    const double targetEnd   = currentFrameTime - extraWall - (0.5 * stepWallDur + inputWindowSec);

    auto& prof = bmi::bench::TraceCollector::get();

    if (firstFrame) {
        skipUpdate    = true;
        firstFrame    = false;
        lastFrameTime = currentFrameTime;
        m_simClock    = targetEnd;
        inputVector.clear();
        prof.onReset();
        return true;
    }

    const size_t newCount = pl->m_queuedButtons.size();
    inputVector.insert(inputVector.end(), pl->m_queuedButtons.begin(), pl->m_queuedButtons.end());
    prof.onRx(newCount, inputVector.size(), currentFrameTime);
    pl->m_queuedButtons.clear();

    const double dtRealMs = (currentFrameTime - lastFrameTime) * 1000.0;
    double phaseErr = 0.0;
    int resync = 0;
    if (epochChanged) {
        // Re-anchor cleanly when PlayLayer, scale, TPS, Input Window, or extraDelta source changes
        m_simClock = targetEnd - wallCovered;
    } else {
        const double actualEnd = m_simClock + wallCovered;
        phaseErr = targetEnd - actualEnd;
        const double resyncLim = std::max(0.012, 2.5 * stepWallDur);
        if (std::abs(phaseErr) > resyncLim) {
            m_simClock = targetEnd - wallCovered;
            resync = 1;
            if (++m_resyncCountRun >= 5) {
                m_pendingResyncCnt = std::max(m_pendingResyncCnt, m_resyncCountRun);
            }
        } else {
            m_simClock += 0.005 * phaseErr;
        }
    }

    int inputIdx = 0;
    int clampedThisFrame = 0;
    for (int i = 0; i < stepCount; ++i) {
        const double stepStart = m_simClock + stepWallDur * static_cast<double>(i);
        const double stepEnd   = stepStart + stepWallDur;
        double elapsedTime     = 0.0;

        while (inputIdx < static_cast<int>(inputVector.size())) {
            PlayerButtonCommand input = inputVector[inputIdx];
            double ts = input.m_timestamp / androidFactor;
            if (ts <= 0.0 || ts > currentFrameTime + 0.05 || ts < currentFrameTime - 0.5) {
                ts = currentFrameTime;
                input.m_timestamp = ts * androidFactor;
            } else {
                inspectTimestampGranularity(ts);
            }

            if (ts < stepEnd) {
                double inputTime = std::clamp((ts - stepStart) / stepWallDur, 0.0, 1.0);
                double dtMult    = std::clamp(inputTime - elapsedTime, kSmallestFloat, 1.0);
                stepQueue.emplace_back(Step{ input, dtMult, false });
                if (ts < stepStart) clampedThisFrame++;
                prof.onSched(
                    static_cast<size_t>(inputIdx), ts, currentFrameTime,
                    inputTime, input.m_isPush, i, stepCount, ts < stepStart
                );
                elapsedTime = std::max(elapsedTime, inputTime);
                inputIdx++;
            } else {
                break;
            }
        }

        stepQueue.emplace_back(Step{ kEmptyInput, std::max(kSmallestFloat, 1.0 - elapsedTime), true });
    }

    const bool diagAnomaly = epochChanged || (resync != 0) || (clampedThisFrame > 0) || (dtRealMs > 8.5);
    if (cfg.debugLog.load(std::memory_order_relaxed) && (m_diagFrames < 5 || (diagAnomaly && m_diagFrames < 120))) {
        m_diagFrames++;
        double sc = CCDirector::sharedDirector()->getScheduler()->getTimeScale();
        geode::log::info(
            "BMI SimDiag #{}: dtReal={:.3f} dirDt={:.3f} updDt={:.3f} modDt={:.3f} qnt={} "
            "tw={:.2f} sched={:.3f} scale={:.4f} chg={} steps={} plEx={:.3f} hid={} estEx={:.3f} "
            "tps={:.2f} pErr={:+.3f} res={} clmp={}",
            m_diagFrames, dtRealMs, m_rawFrameDt * 1000.0, m_rawUpdateDt * 1000.0,
            modifiedDelta * 1000.0, m_lastInputQuant ? 1 : 0,
            tw, sc, totalScale, epochChanged ? 1 : 0, stepCount,
            static_cast<double>(pl->m_extraDelta) * 1000.0, m_useHiddenExtra ? 1 : 0,
            m_estExtraDelta * 1000.0, effTps, phaseErr * 1000.0, resync, clampedThisFrame
        );
    }

    m_simClock   += wallCovered;
    lastFrameTime = currentFrameTime;
    inputVector.erase(inputVector.begin(), inputVector.begin() + inputIdx);
    prof.onConsume(inputIdx);
    prof.onFrame(
        currentFrameTime, dtRealMs, modifiedDelta * 1000.0, extraWall * 1000.0,
        (currentFrameTime - m_simClock) * 1000.0, phaseErr * 1000.0,
        pl, stepCount, resync
    );
    return true;
}

int AndroidSimClock::consumeResyncWarning() {
    int cnt = m_pendingResyncCnt;
    m_pendingResyncCnt = 0;
    return (cnt >= 5) ? cnt : 0;
}

} // namespace bmi::physics
