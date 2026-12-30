// AndroidSimClock overview:
// Anchors CBF sub-tick evaluation to CLOCK_MONOTONIC + game step remainder:
//   targetEnd = t_frame - extraWall - 0.5 * stepWallDur - inputWindowMs
// Total game-to-wall scale (Timewarp * Speedhack) is measured directly per frame from:
//   - cocos2d::CCScheduler::update (Priority::First) / CCDirector::getDeltaTime() -> raw pre-speedhack dt
//   - GJBaseGameLayer::update (Priority::First) -> unquantized post-speedhack/timewarp dt
//     captured BEFORE external TPS bypass hooks quantize dt into integer steps.
// On Timewarp / TPS / InputWindow changes within the same PlayLayer, m_simClock bridges
// continuously from its previous endpoint to targetEnd instead of jumping backward in time.
// When Custom TPS Support is ON and a TPS mod hides its sub-tick remainder outside
// PlayLayer::m_extraDelta, the exact per-frame remainder delta is tracked across frames.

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
    m_rawUpdateDt.reset();
    m_gmdCalledFrame = true;
    m_lastInputQuant = false;
    m_quantStreak    = 0;
    m_diagFrames     = 0;
    if (m_resyncCountRun >= 5) {
        m_pendingResyncCnt = std::max(m_pendingResyncCnt, m_resyncCountRun);
    }
    m_resyncCountRun = 0;
    m_totalScale.reset();
    m_epoch.reset();
    m_estExtraDelta.reset();
    m_prevPlExtra.reset();
    m_lastStepGameDt = 1.0 / 240.0;
    m_useHiddenExtra = false;
}

void AndroidSimClock::onSchedulerUpdate(double rawDt) {
    // Prefer CCDirector::getDeltaTime() (m_fDeltaTime set before CCScheduler::update),
    // falling back to the Priority::First dt argument.
    double dirDt = 0.0;
    if (auto* dir = CCDirector::sharedDirector()) {
        dirDt = static_cast<double>(dir->getDeltaTime());
    }
    m_rawFrameDt = (dirDt > 1e-6) ? dirDt : rawDt;
}

void AndroidSimClock::onGameUpdate(GJBaseGameLayer* gbl, double rawUpdateDt) {
    PlayLayer* pl = PlayLayer::get();
    if (!pl || gbl != static_cast<GJBaseGameLayer*>(pl)) {
        return;
    }

    // If the previous frame had a valid PlayLayer::update but an external TPS bypass skipped
    // getModifiedDelta altogether (0-step slow-motion frame), fold its unquantized game dt
    // into our hidden remainder accumulator.
    if (m_rawUpdateDt.has_value() && !m_gmdCalledFrame && m_useHiddenExtra && m_estExtraDelta.has_value() &&
        !pl->m_playerDied && !pl->m_isPaused && *m_rawUpdateDt > 0.0 && *m_rawUpdateDt <= 2.0) {
        m_estExtraDelta = std::clamp(*m_estExtraDelta + *m_rawUpdateDt, 0.0, m_lastStepGameDt);
    }

    if (rawUpdateDt > 0.0) {
        m_rawUpdateDt = rawUpdateDt;
    } else {
        m_rawUpdateDt.reset();
    }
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

    const bool customTpsOn = bmi::core::Config::get().customTpsSupport.load(std::memory_order_relaxed);
    const double candidateGameDt = (m_rawUpdateDt.has_value() && *m_rawUpdateDt > 1e-6)
        ? *m_rawUpdateDt
        : rawGameDt;
    const double curExtra = static_cast<double>(pl->m_extraDelta);

    // Only run external TPS-bypass quantization detection when Custom TPS Support is enabled.
    // On vanilla 240 TPS, PlayLayer::m_extraDelta is always authoritative (prevents false trips on 60/120/240 Hz).
    bool inputAlreadyQuantized = false;
    if (customTpsOn) {
        const bool frameExactMatch =
            (curExtra <= 1e-7) &&
            (modifiedDelta > 1e-6) &&
            (std::abs(candidateGameDt - modifiedDelta) <= 1e-6);
        if (frameExactMatch) {
            if (m_quantStreak < 8) m_quantStreak++;
        } else {
            m_quantStreak = 0;
        }
        inputAlreadyQuantized = (m_quantStreak >= 4);
    } else {
        m_quantStreak = 0;
    }
    m_lastInputQuant = inputAlreadyQuantized;

    // 1. Exact per-frame totalScale (Timewarp * any Speedhack) on Frame 0.
    double measuredScale = m_totalScale.value_or(schedScale);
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
                m_totalScale = std::max(1e-4, measuredScale);
            }
        } else if (!m_totalScale.has_value()) {
            m_totalScale = std::max(1e-4, schedScale);
        }
    } else {
        // Defensive fallback when input was already quantized before GJBaseGameLayer::update:
        // trust CCScheduler::getTimeScale() cleanly (zero per-frame scaleChanged spam).
        m_totalScale = std::max(1e-4, schedScale);
    }
    const double activeScale = m_totalScale.value_or(std::max(1e-4, schedScale));

    // 2. Step game-duration estimate (upper bound for hidden accumulator tracking)
    double tps = CustomTpsTracker::get().effectiveTps();
    if (tps >= 30.0 && tps <= 10000.0) {
        m_lastStepGameDt = std::min(1.0, tw) / tps;
    }

    // 3. Track PlayLayer::m_extraDelta (vanilla) or hidden TPS-bypass remainder (Eclipse/etc.).
    if (!customTpsOn) {
        m_useHiddenExtra = false;
        m_estExtraDelta  = curExtra;
        m_prevPlExtra    = curExtra;
        return;
    }

    const double unquantizedGameDt = inputAlreadyQuantized
        ? (m_rawFrameDt * activeScale)
        : candidateGameDt;
    const double dRem = unquantizedGameDt - modifiedDelta;

    if (inputAlreadyQuantized) {
        m_useHiddenExtra = true;
    } else if (!m_prevPlExtra.has_value()) {
        if (std::abs(curExtra) > 2e-5) {
            m_useHiddenExtra = false;
        } else if (std::abs(dRem) > 2e-5) {
            m_useHiddenExtra = true;
        }
    } else {
        const double dPl    = curExtra - *m_prevPlExtra;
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
    m_prevPlExtra = curExtra;

    if (!m_useHiddenExtra) {
        m_estExtraDelta = curExtra;
    } else {
        if (!m_estExtraDelta.has_value()) {
            m_estExtraDelta = 0.5 * m_lastStepGameDt;
        } else if (unquantizedGameDt > 0.0 && m_rawFrameDt <= 0.055 && unquantizedGameDt <= 2.0) {
            m_estExtraDelta = std::clamp(*m_estExtraDelta + dRem, 0.0, m_lastStepGameDt);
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
    double totalScale = m_totalScale.value_or(0.0);
    if (!m_totalScale.has_value()) {
        double schedScale = static_cast<double>(CCDirector::sharedDirector()->getScheduler()->getTimeScale());
        totalScale   = (schedScale > 1e-4) ? schedScale : tw;
        m_totalScale = totalScale;
    }

    const double inputWindowSec = bmi::limits::clampInputWindowMs(
        cfg.inputWindowMs.load(std::memory_order_relaxed)
    ) / 1000.0;
    const double effTps     = CustomTpsTracker::get().effectiveTps();
    const double stepGameDt = modifiedDelta / static_cast<double>(stepCount);
    m_lastStepGameDt        = stepGameDt;
    if (m_useHiddenExtra && m_estExtraDelta.has_value()) {
        m_estExtraDelta = std::clamp(*m_estExtraDelta, 0.0, stepGameDt);
    }

    const bool samePlayLayer = m_epoch.has_value() && (pl == m_epoch->pl);
    const bool epochChanged  = !firstFrame && (
        !m_epoch.has_value() ||
        !samePlayLayer ||
        (std::abs(totalScale - m_epoch->totalScale) > 1e-3 * std::max(1.0, m_epoch->totalScale)) ||
        (std::abs(effTps - m_epoch->effectiveTps) > 0.005) ||
        (std::abs(inputWindowSec - m_epoch->inputWindowSec) > 1e-6) ||
        (m_useHiddenExtra != m_epoch->useHiddenExtra)
    );
    m_epoch = ClockEpoch{pl, totalScale, effTps, inputWindowSec, m_useHiddenExtra};

    const double curExtra    = (m_useHiddenExtra && m_estExtraDelta.has_value())
        ? *m_estExtraDelta
        : static_cast<double>(pl->m_extraDelta);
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
    pl->m_queuedButtons.clear();

    // Sanitize timestamps and stable-sort before scheduling so 2-Player / rescued inputs
    // can never block the chronological loop on an out-of-order timestamp.
    for (auto& cmd : inputVector) {
        double ts = cmd.m_timestamp / androidFactor;
        if (ts <= 0.0 || ts > currentFrameTime + 0.05 || ts < currentFrameTime - 0.5) {
            cmd.m_timestamp = currentFrameTime * androidFactor;
        }
    }
    if (inputVector.size() > 1) {
        std::stable_sort(
            inputVector.begin(), inputVector.end(),
            [](const PlayerButtonCommand& a, const PlayerButtonCommand& b) {
                return a.m_timestamp < b.m_timestamp;
            }
        );
    }
    prof.onRx(newCount, inputVector.size(), currentFrameTime);

    const double dtRealSec = currentFrameTime - lastFrameTime;
    const double dtRealMs  = dtRealSec * 1000.0;
    double phaseErr = 0.0;
    int resync = 0;

    // Frame-local scheduling window (equals [m_simClock, m_simClock + wallCovered] in steady state).
    // On an epoch change (e.g. abrupt Timewarp jump 1.99 -> 0.16), bridge continuously from the
    // previous m_simClock to targetEnd instead of jumping wallCovered backward into already-simulated time.
    double frameStepWallDur = stepWallDur;
    double nextSimClock     = m_simClock + wallCovered;
    bool   holdRelockFrame  = false;

    if (epochChanged) {
        if (samePlayLayer) {
            const double span    = targetEnd - m_simClock;
            const double maxSpan = std::max(0.060, std::max(0.0, dtRealSec) * 1.5 + 0.020);
            if (span > 1e-4 && span <= maxSpan) {
                // Continuous transition: spread steps evenly across [m_simClock, targetEnd]
                frameStepWallDur = span / static_cast<double>(stepCount);
                nextSimClock     = targetEnd;
            } else if (span <= 1e-4 && (m_simClock - targetEnd) <= 0.030) {
                // Target shifted slightly behind m_simClock (e.g. sudden Timewarp drop at high FPS
                // or user raised Input Window): emit only events strictly earlier than targetEnd,
                // hold newer events for the next frame, and re-lock m_simClock = targetEnd cleanly.
                holdRelockFrame = true;
                nextSimClock    = targetEnd;
            } else {
                // Large discontinuity (pause/stall): hard anchor
                m_simClock   = targetEnd - wallCovered;
                nextSimClock = targetEnd;
            }
        } else {
            m_simClock   = targetEnd - wallCovered;
            nextSimClock = targetEnd;
        }
    } else {
        const double actualEnd = m_simClock + wallCovered;
        phaseErr = targetEnd - actualEnd;
        const double resyncLim = std::max(0.012, 2.5 * stepWallDur);
        if (std::abs(phaseErr) > resyncLim) {
            m_simClock   = targetEnd - wallCovered;
            nextSimClock = targetEnd;
            resync = 1;
            if (++m_resyncCountRun >= 5) {
                m_pendingResyncCnt = std::max(m_pendingResyncCnt, m_resyncCountRun);
            }
        } else {
            m_simClock  += 0.005 * phaseErr;
            nextSimClock = m_simClock + wallCovered;
        }
    }

    int inputIdx = 0;
    int clampedThisFrame = 0;
    if (holdRelockFrame) {
        // Drain only overdue inputs (< targetEnd) on step 0; let normal inputs wait cleanly for next frame
        for (int i = 0; i < stepCount; ++i) {
            if (i == 0) {
                while (inputIdx < static_cast<int>(inputVector.size())) {
                    PlayerButtonCommand input = inputVector[inputIdx];
                    double ts = input.m_timestamp / androidFactor;
                    if (ts < targetEnd) {
                        inspectTimestampGranularity(ts);
                        stepQueue.emplace_back(Step{ input, kSmallestFloat, false });
                        clampedThisFrame++;
                        prof.onSched(
                            static_cast<size_t>(inputIdx), ts, currentFrameTime,
                            0.0, input.m_isPush, 0, stepCount, true
                        );
                        inputIdx++;
                    } else {
                        break;
                    }
                }
            }
            stepQueue.emplace_back(Step{ kEmptyInput, 1.0, true });
        }
    } else {
        for (int i = 0; i < stepCount; ++i) {
            const double stepStart = m_simClock + frameStepWallDur * static_cast<double>(i);
            const double stepEnd   = stepStart + frameStepWallDur;
            double elapsedTime     = 0.0;

            while (inputIdx < static_cast<int>(inputVector.size())) {
                PlayerButtonCommand input = inputVector[inputIdx];
                double ts = input.m_timestamp / androidFactor;

                if (ts < stepEnd) {
                    inspectTimestampGranularity(ts);
                    double inputTime = std::clamp((ts - stepStart) / frameStepWallDur, 0.0, 1.0);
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
    }

    const bool diagAnomaly = epochChanged || (resync != 0) || (clampedThisFrame > 0) || (dtRealMs > 8.5);
    if (cfg.debugLog.load(std::memory_order_relaxed) && (m_diagFrames < 5 || (diagAnomaly && m_diagFrames < 120))) {
        m_diagFrames++;
        double sc = CCDirector::sharedDirector()->getScheduler()->getTimeScale();
        geode::log::info(
            "BMI SimDiag #{}: dtReal={:.3f} dirDt={:.3f} updDt={:.3f} modDt={:.3f} qnt={} "
            "tw={:.2f} sched={:.3f} scale={:.4f} chg={} hold={} steps={} plEx={:.3f} hid={} estEx={:.3f} "
            "tps={:.2f} pErr={:+.3f} res={} clmp={}",
            m_diagFrames, dtRealMs, m_rawFrameDt * 1000.0, m_rawUpdateDt.value_or(0.0) * 1000.0,
            modifiedDelta * 1000.0, m_lastInputQuant ? 1 : 0,
            tw, sc, totalScale, epochChanged ? 1 : 0, holdRelockFrame ? 1 : 0, stepCount,
            static_cast<double>(pl->m_extraDelta) * 1000.0, m_useHiddenExtra ? 1 : 0,
            m_estExtraDelta.value_or(0.0) * 1000.0, effTps, phaseErr * 1000.0, resync, clampedThisFrame
        );
    }

    m_simClock    = nextSimClock;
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
