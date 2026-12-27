#include "wave_runner.hpp"
#include "trace_collector.hpp"
#include "../core/clock.hpp"
#include "../core/config.hpp"
#include "../physics/sim_clock.hpp"
#include "../platform/android/touch_bridge.hpp"
#include <Geode/Geode.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace bmi::bench {

namespace {

double percentile(const std::vector<double>& sorted, double p) {
    if (sorted.empty()) return 0.0;
    double idx  = p * static_cast<double>(sorted.size() - 1);
    size_t lo   = static_cast<size_t>(std::floor(idx));
    size_t hi   = static_cast<size_t>(std::ceil(idx));
    double frac = idx - static_cast<double>(lo);
    return sorted[lo] * (1.0 - frac) + sorted[hi] * frac;
}

} // namespace

const char* wavePresetName(WavePreset preset) {
    switch (preset) {
        case WavePreset::Standard:   return "Standard (37.3ms / 37.3ms)";
        case WavePreset::MicroClick: return "Micro-Click (12.0ms / 12.0ms)";
        case WavePreset::FastTap:    return "Fast Tap (8.0ms / 50.0ms)";
        default:                     return "Standard";
    }
}

WaveRunner& WaveRunner::get() {
    static WaveRunner inst;
    return inst;
}

WaveRunner::~WaveRunner() {
    stopThread();
}

bool WaveRunner::arm(WavePreset preset) {
    if (isBusy()) return false;
    if (!bmi::platform::TouchBridge::get().isReady()) return false;

    m_preset = preset;
    switch (preset) {
        case WavePreset::Standard:
            m_holdMs = 37.3; m_releaseMs = 37.3; m_cycles = 60;
            break;
        case WavePreset::MicroClick:
            m_holdMs = 12.0; m_releaseMs = 12.0; m_cycles = 100;
            break;
        case WavePreset::FastTap:
            m_holdMs = 8.0; m_releaseMs = 50.0; m_cycles = 60;
            break;
    }

    m_injectedEdges.store(0, std::memory_order_relaxed);
    m_stopFlag.store(false, std::memory_order_relaxed);
    m_threadDone.store(false, std::memory_order_relaxed);
    m_finishWaitNs = 0;
    m_lastResult   = {};
    m_state        = WaveRunState::Armed;

    geode::log::info("BMI WaveRunner: armed preset='{}' ({} cycles)", wavePresetName(preset), m_cycles);
    return true;
}

void WaveRunner::stopThread() {
    m_stopFlag.store(true, std::memory_order_release);
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

void WaveRunner::cancel() {
    if (!isBusy()) return;
    stopThread();
    bmi::physics::AndroidSimClock::get().setSyntheticInputActive(false);
    TraceCollector::get().cancelInternal();
    m_state = WaveRunState::Idle;
    geode::log::info("BMI WaveRunner: cancelled");
}

void WaveRunner::beginInjection() {
    m_startSync  = bmi::sync::FramePacer::get().snapshot();
    m_runStartNs = bmi::clock::nowMonotonicNs();
    m_injectedEdges.store(0, std::memory_order_relaxed);
    m_stopFlag.store(false, std::memory_order_release);
    m_threadDone.store(false, std::memory_order_release);
    m_finishWaitNs = 0;

    // Prevent synthetic ms-quantized events from falsely downgrading TouchTimestamps (fixes CRIT-5)
    bmi::physics::AndroidSimClock::get().setSyntheticInputActive(true);
    TraceCollector::get().startInternal();

    m_state  = WaveRunState::Running;
    m_thread = std::thread(&WaveRunner::injectorThreadFunc, this);
    geode::log::info("BMI WaveRunner: synthetic injection started");
}

void WaveRunner::injectorThreadFunc() {
    (void)bmi::clock::configureThreadTimerSlack();

    const int64_t holdNs = static_cast<int64_t>(m_holdMs * 1'000'000.0);
    const int64_t relNs  = static_cast<int64_t>(m_releaseMs * 1'000'000.0);

    auto& bridge = bmi::platform::TouchBridge::get();
    int64_t nextEdgeNs = bmi::clock::nowMonotonicNs() + 10'000'000LL;
    bool isHeld = false;
    int64_t downTimeMs = 0;

    for (int i = 0; i < m_cycles; ++i) {
        if (!bmi::clock::sleepInterruptibleUntilNs(nextEdgeNs, m_stopFlag)) break;

        int64_t nowMs = bmi::clock::nowMonotonicNs() / 1'000'000LL;
        downTimeMs = nowMs;
        if (bridge.injectSyntheticTouch(0 /* ACTION_DOWN */, 0.72f, 0.50f, downTimeMs, nowMs)) {
            isHeld = true;
            m_injectedEdges.fetch_add(1, std::memory_order_relaxed);
        }

        nextEdgeNs += holdNs;
        if (!bmi::clock::sleepInterruptibleUntilNs(nextEdgeNs, m_stopFlag)) break;

        int64_t upMs = bmi::clock::nowMonotonicNs() / 1'000'000LL;
        if (bridge.injectSyntheticTouch(1 /* ACTION_UP */, 0.72f, 0.50f, downTimeMs, upMs)) {
            isHeld = false;
            m_injectedEdges.fetch_add(1, std::memory_order_relaxed);
        }

        nextEdgeNs += relNs;
    }

    if (isHeld) {
        int64_t upMs = bmi::clock::nowMonotonicNs() / 1'000'000LL;
        bridge.injectSyntheticTouch(1 /* ACTION_UP */, 0.72f, 0.50f, downTimeMs, upMs);
    }

    m_threadDone.store(true, std::memory_order_release);
}

void WaveRunner::tick() {
    if (!isBusy()) return;

    auto* pl = PlayLayer::get();
    bool activePlay = pl && !pl->m_isPaused && !pl->m_hasCompletedLevel && !pl->m_playerDied;

    if (m_state == WaveRunState::Armed) {
        if (activePlay) {
            m_warmupEndNs = bmi::clock::nowMonotonicNs() + 500'000'000LL;
            m_state = WaveRunState::Warmup;
            geode::log::info("BMI WaveRunner: PlayLayer active, warming up 0.5s...");
        }
        return;
    }

    if (m_state == WaveRunState::Warmup) {
        if (!activePlay) {
            m_state = WaveRunState::Armed;
            return;
        }
        if (bmi::clock::nowMonotonicNs() >= m_warmupEndNs) {
            beginInjection();
        }
        return;
    }

    if (m_state == WaveRunState::Running) {
        if (!pl || pl->m_isPaused || pl->m_hasCompletedLevel) {
            finalize(false, true);
            return;
        }
        if (pl->m_playerDied) {
            finalize(true, false);
            return;
        }
        if (m_threadDone.load(std::memory_order_acquire)) {
            int64_t now = bmi::clock::nowMonotonicNs();
            if (m_finishWaitNs == 0) {
                m_finishWaitNs = now + 80'000'000LL;
            } else if (now >= m_finishWaitNs) {
                finalize(false, false);
            }
        }
    }
}

void WaveRunner::finalize(bool abortedByDeath, bool abortedByPause) {
    stopThread();
    bmi::physics::AndroidSimClock::get().setSyntheticInputActive(false);

    std::vector<TraceEvent> events;
    std::vector<TraceFrame> frames;
    TraceCollector::get().stopInternal(events, frames);

    auto endSync = bmi::sync::FramePacer::get().snapshot();
    auto& cfg    = bmi::core::Config::get();

    WaveTestResult res{};
    res.preset         = m_preset;
    res.holdMs         = m_holdMs;
    res.releaseMs      = m_releaseMs;
    res.plannedCycles  = m_cycles;
    res.injectedEdges  = m_injectedEdges.load(std::memory_order_relaxed);
    res.executedEvents = static_cast<int>(events.size());
    res.frameCount     = static_cast<int>(frames.size());
    res.abortedByDeath = abortedByDeath;
    res.abortedByPause = abortedByPause;
    res.cbfWasActive   = cfg.cbfEnabled.load(std::memory_order_relaxed) &&
                         cfg.precisionFix.load(std::memory_order_relaxed);

    res.hwHz           = endSync.hwHz;
    res.latchMissDelta = std::max(0, endSync.latchMissCnt - m_startSync.latchMissCnt);
    res.overrunDelta   = std::max(0, endSync.overrunCnt - m_startSync.overrunCnt);
    res.drainDelta     = std::max(0, endSync.drainCnt - m_startSync.drainCnt);
    res.a2pMs          = endSync.a2pMs;
    res.l2pMs          = endSync.l2pMs;
    res.waitMs         = endSync.waitMs;

    std::vector<double> evToExecMs;
    std::vector<double> rxToExecMs;
    evToExecMs.reserve(events.size());
    rxToExecMs.reserve(events.size());
    for (auto const& e : events) {
        if (e.clamped) res.clampedEvents++;
        double e2e = (e.tExec - e.tEv) * 1000.0;
        double r2e = (e.tExec - e.tRx) * 1000.0;
        if (e2e >= 0.0 && e2e < 200.0) evToExecMs.push_back(e2e);
        if (r2e >= 0.0 && r2e < 200.0) rxToExecMs.push_back(r2e);
    }
    if (!events.empty()) {
        res.clampedPct = 100.0 * static_cast<double>(res.clampedEvents) / static_cast<double>(events.size());
    }
    if (!evToExecMs.empty()) {
        std::sort(evToExecMs.begin(), evToExecMs.end());
        res.evToExecP50Ms = percentile(evToExecMs, 0.50);
        res.evToExecP95Ms = percentile(evToExecMs, 0.95);
        res.evToExecMaxMs = evToExecMs.back();
    }
    if (!rxToExecMs.empty()) {
        std::sort(rxToExecMs.begin(), rxToExecMs.end());
        res.rxToExecP95Ms = percentile(rxToExecMs, 0.95);
    }

    std::vector<double> dts;
    dts.reserve(frames.size());
    double dtSum = 0.0;
    for (auto const& f : frames) {
        if (f.resync) res.resyncCount++;
        double absErr = std::abs(f.phaseErrMs);
        if (absErr > res.phaseErrMaxMs) res.phaseErrMaxMs = absErr;
        if (f.dtRealMs > 0.1 && f.dtRealMs < 200.0) {
            dts.push_back(f.dtRealMs);
            dtSum += f.dtRealMs;
        }
    }
    if (!dts.empty()) {
        std::sort(dts.begin(), dts.end());
        double avgDt = dtSum / static_cast<double>(dts.size());
        res.avgFps   = (avgDt > 0.0) ? (1000.0 / avgDt) : 0.0;
        res.dtP95Ms  = percentile(dts, 0.95);
        res.dtMaxMs  = dts.back();
    }

    res.valid = (res.injectedEdges >= 4);

    if (abortedByPause) {
        res.verdict = ProbeVerdict::Yellow;
        res.summary = "Test stopped early (paused or exited level).";
    } else if (abortedByDeath) {
        res.verdict = ProbeVerdict::Yellow;
        res.summary = "Player died during test. Use an open wave corridor level for a full run.";
    } else if (!res.cbfWasActive) {
        res.verdict = (res.latchMissDelta == 0 && res.overrunDelta <= 1) ? ProbeVerdict::Green : ProbeVerdict::Yellow;
        res.summary = "Completed in Vanilla/BMI mode (CBF Precision Fix OFF - frame pacing metrics recorded).";
    } else if (res.executedEvents < 4) {
        // Fixes MED-3: never report PASS (GOOD) if synthetic touches failed to reach PlayLayer
        res.verdict = ProbeVerdict::Red;
        res.summary = "Synthetic touches were not received by PlayLayer. Check Touch Bridge status and try again.";
    } else if (res.clampedEvents == 0 && res.resyncCount == 0 && res.latchMissDelta <= 1) {
        res.verdict = ProbeVerdict::Green;
        res.summary = "Excellent: 0% clamped inputs, 0 clock resyncs, stable frame pacing.";
    } else if (res.clampedPct <= 3.0 && res.resyncCount <= 1) {
        res.verdict = ProbeVerdict::Yellow;
        res.summary = "Minor boundary clamping or jitter detected. Consider increasing Input Window by +0.3ms.";
    } else {
        res.verdict = ProbeVerdict::Red;
        res.summary = "Noticeable input clamping or frame instability. Raise Input Window or VSync Safety Margin.";
    }

    m_lastResult = res;
    m_state      = WaveRunState::Finished;

    geode::log::info(
        "BMI WaveRunner done: inj={} exec={} clamped={} ({:.1f}%) e2e(p50={:.2f}/p95={:.2f}ms) fps={:.1f} resync={} latchMiss={}",
        res.injectedEdges, res.executedEvents, res.clampedEvents, res.clampedPct,
        res.evToExecP50Ms, res.evToExecP95Ms, res.avgFps, res.resyncCount, res.latchMissDelta
    );
}

} // namespace bmi::bench
