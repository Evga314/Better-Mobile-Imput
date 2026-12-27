// AndroidSimClock overview:
// Anchors CBF sub-tick evaluation to CLOCK_MONOTONIC + PlayLayer::m_extraDelta:
//   targetEnd = t_frame - extraWall - 0.5 * stepWallDur - inputWindowMs
// This eliminates Android frame-delta jitter and prevents late OS touch packets from
// being clamped to physics step boundaries (0% clamped when Input Window is calibrated).

#include "sim_clock.hpp"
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
    m_simClock = 0.0;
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

    double timeScale = static_cast<double>(CCDirector::sharedDirector()->getScheduler()->getTimeScale());
    if (timeScale <= 1e-4) timeScale = std::max(0.01, static_cast<double>(timewarp));

    const double inputWindowSec = bmi::limits::clampInputWindowMs(
        cfg.inputWindowMs.load(std::memory_order_relaxed)
    ) / 1000.0;
    const double wallCovered = modifiedDelta / timeScale;
    const double stepWallDur = wallCovered / static_cast<double>(stepCount);
    const double extraWall   = static_cast<double>(pl->m_extraDelta) / timeScale;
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

    const double dtRealMs  = (currentFrameTime - lastFrameTime) * 1000.0;
    const double actualEnd = m_simClock + wallCovered;
    const double phaseErr  = targetEnd - actualEnd;
    const double resyncLim = std::max(0.012, 2.5 * stepWallDur);
    int resync = 0;
    if (std::abs(phaseErr) > resyncLim) {
        m_simClock = targetEnd - wallCovered;
        resync = 1;
    } else {
        m_simClock += 0.005 * phaseErr;
    }

    int inputIdx = 0;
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

} // namespace bmi::physics
