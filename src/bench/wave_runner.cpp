#include "wave_runner.hpp"
#include "trace_collector.hpp"
#include "../core/clock.hpp"
#include "../core/config.hpp"
#include "../core/limits.hpp"
#include "../core/status.hpp"
#include "../physics/sim_clock.hpp"
#include <Geode/Geode.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace geode::prelude;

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

double getAndroidTimestampFactor() {
    static double factor = []() {
        VersionInfo ver = Loader::get()->getVersion();
        return (ver.getMajor() == 5 && ver.getMinor() <= 3) ? 1000.0 : 1.0;
    }();
    return factor;
}

// Smooth deterministic delivery latency in [p50..p95] ms so SensorProfile runs are 100% reproducible
int64_t computeVirtualDelayNs(size_t edgeIdx, double p50Ms, double p95Ms) {
    if (p50Ms <= 0.0 && p95Ms <= 0.0) return 0;
    double lo = std::max(0.0, p50Ms);
    double hi = std::max(lo, p95Ms);
    // Low-discrepancy golden-ratio sequence in [0, 1)
    double u = std::fmod(static_cast<double>(edgeIdx + 1) * 0.6180339887498949, 1.0);
    double ms = lo + (hi - lo) * u;
    return static_cast<int64_t>(std::llround(ms * 1'000'000.0));
}

} // namespace

std::string formatWaveDurationMs(double ms, bool allowNanos) {
    char buf[48];
    if (!allowNanos) {
        std::snprintf(buf, sizeof(buf), "%.0f", std::round(ms));
        return buf;
    }
    std::snprintf(buf, sizeof(buf), "%.6f", ms);
    std::string s(buf);
    while (s.size() > 1 && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

const char* wavePresetName(WavePreset preset) {
    switch (preset) {
        case WavePreset::Standard: return "Standard (37.3 / 37.3 ms)";
        case WavePreset::CoS240:   return "240 TPS / CoS (12.5 / 12.5 ms)";
        case WavePreset::Fast:     return "Fast (7.3 / 7.3 ms)";
        case WavePreset::Custom:   return "Custom";
        default:                   return "Standard";
    }
}

const char* waveDeliveryModeName(WaveDeliveryMode mode) {
    switch (mode) {
        case WaveDeliveryMode::Ideal:         return "Virtual Kernel (0 ms)";
        case WaveDeliveryMode::SensorProfile: return "Virtual Kernel (Sensor Profile)";
        default:                              return "Virtual Kernel";
    }
}

WaveRunner& WaveRunner::get() {
    static WaveRunner inst;
    return inst;
}

bool WaveRunner::supportsNanosecondInput() const {
    int api = bmi::core::StatusRegistry::get().apiLevel();
    return (api == 0 || api >= 34);
}

void WaveRunner::ensurePrefsLoaded() {
    if (m_prefsLoaded) return;
    m_prefsLoaded = true;

    auto* mod = Mod::get();
    int p = static_cast<int>(mod->getSavedValue<int64_t>("wave-preset", 0));
    if (p < 0 || p > 3) p = 0;
    m_selPreset = static_cast<WavePreset>(p);

    int d = static_cast<int>(mod->getSavedValue<int64_t>("wave-delivery-mode", 0));
    if (d < 0 || d > 1) d = 0;
    m_selDelivery = static_cast<WaveDeliveryMode>(d);

    bool nanos = supportsNanosecondInput();
    m_customHoldMs = bmi::limits::clampWaveDurationMs(
        mod->getSavedValue<double>("wave-custom-hold-ms", bmi::limits::kWaveStdHoldMs), nanos
    );
    m_customRelMs = bmi::limits::clampWaveDurationMs(
        mod->getSavedValue<double>("wave-custom-rel-ms", bmi::limits::kWaveStdRelMs), nanos
    );
    m_customCycles = bmi::limits::clampWaveCycles(
        mod->getSavedValue<int64_t>("wave-custom-cycles", bmi::limits::kWaveStdCycles)
    );
}

WavePreset WaveRunner::selectedPreset() {
    ensurePrefsLoaded();
    return m_selPreset;
}

void WaveRunner::setSelectedPreset(WavePreset preset) {
    ensurePrefsLoaded();
    m_selPreset = preset;
    Mod::get()->setSavedValue<int64_t>("wave-preset", static_cast<int64_t>(preset));
}

WaveDeliveryMode WaveRunner::deliveryMode() {
    ensurePrefsLoaded();
    return m_selDelivery;
}

void WaveRunner::setDeliveryMode(WaveDeliveryMode mode) {
    ensurePrefsLoaded();
    m_selDelivery = mode;
    Mod::get()->setSavedValue<int64_t>("wave-delivery-mode", static_cast<int64_t>(mode));
}

double WaveRunner::customHoldMs() {
    ensurePrefsLoaded();
    return m_customHoldMs;
}

double WaveRunner::customReleaseMs() {
    ensurePrefsLoaded();
    return m_customRelMs;
}

int WaveRunner::customCycles() {
    ensurePrefsLoaded();
    return m_customCycles;
}

void WaveRunner::setCustomHoldMs(double ms) {
    ensurePrefsLoaded();
    m_customHoldMs = bmi::limits::clampWaveDurationMs(ms, supportsNanosecondInput());
    Mod::get()->setSavedValue<double>("wave-custom-hold-ms", m_customHoldMs);
}

void WaveRunner::setCustomReleaseMs(double ms) {
    ensurePrefsLoaded();
    m_customRelMs = bmi::limits::clampWaveDurationMs(ms, supportsNanosecondInput());
    Mod::get()->setSavedValue<double>("wave-custom-rel-ms", m_customRelMs);
}

void WaveRunner::setCustomCycles(int cycles) {
    ensurePrefsLoaded();
    m_customCycles = bmi::limits::clampWaveCycles(cycles);
    Mod::get()->setSavedValue<int64_t>("wave-custom-cycles", m_customCycles);
}

bool WaveRunner::armCurrent() {
    ensurePrefsLoaded();
    if (isBusy()) return false;

    m_runPreset    = m_selPreset;
    m_runDelivery  = m_selDelivery;
    m_runUsesNanos = supportsNanosecondInput();

    switch (m_runPreset) {
        case WavePreset::Standard:
            m_holdMs    = bmi::limits::kWaveStdHoldMs;
            m_releaseMs = bmi::limits::kWaveStdRelMs;
            m_cycles    = bmi::limits::kWaveStdCycles;
            break;
        case WavePreset::CoS240:
            m_holdMs    = bmi::limits::kWaveCosHoldMs;
            m_releaseMs = bmi::limits::kWaveCosRelMs;
            m_cycles    = bmi::limits::kWaveCosCycles;
            break;
        case WavePreset::Fast:
            m_holdMs    = bmi::limits::kWaveFastHoldMs;
            m_releaseMs = bmi::limits::kWaveFastRelMs;
            m_cycles    = bmi::limits::kWaveFastCycles;
            break;
        case WavePreset::Custom:
            m_holdMs    = bmi::limits::clampWaveDurationMs(m_customHoldMs, m_runUsesNanos);
            m_releaseMs = bmi::limits::clampWaveDurationMs(m_customRelMs, m_runUsesNanos);
            m_cycles    = bmi::limits::clampWaveCycles(m_customCycles);
            break;
    }

    if (m_runDelivery == WaveDeliveryMode::SensorProfile) {
        auto& probe = SensorProbe::get();
        if (probe.hasResult()) {
            m_simDelayP50Ms = probe.lastResult().deliveryP50Ms;
            m_simDelayP95Ms = probe.lastResult().deliveryP95Ms;
        } else {
            m_simDelayP50Ms = 1.20;
            m_simDelayP95Ms = 2.20;
        }
    } else {
        m_simDelayP50Ms = 0.0;
        m_simDelayP95Ms = 0.0;
    }

    m_schedule.clear();
    m_nextEdgeIdx   = 0;
    m_injectedEdges = 0;
    m_isHeld        = false;
    m_finishWaitNs  = 0;
    m_lastResult    = {};
    m_state         = WaveRunState::Armed;

    log::info(
        "BMI WaveRunner (Virtual Kernel): armed preset='{}' hold={}ms rel={}ms cycles={} delivery='{}' res={}",
        wavePresetName(m_runPreset),
        formatWaveDurationMs(m_holdMs, m_runUsesNanos),
        formatWaveDurationMs(m_releaseMs, m_runUsesNanos),
        m_cycles,
        waveDeliveryModeName(m_runDelivery),
        m_runUsesNanos ? "ns" : "1ms"
    );
    return true;
}

void WaveRunner::cancel() {
    if (!isBusy()) return;
    if (m_isHeld) {
        if (auto* pl = PlayLayer::get()) {
            emitButton(pl, false, bmi::clock::nowMonotonicNs());
        }
        m_isHeld = false;
    }
    bmi::physics::AndroidSimClock::get().setSyntheticInputActive(false);
    TraceCollector::get().cancelInternal();
    m_schedule.clear();
    m_state = WaveRunState::Idle;
    log::info("BMI WaveRunner: cancelled");
}

void WaveRunner::beginInjection(int64_t frameNowNs) {
    m_startSync     = bmi::sync::FramePacer::get().snapshot();
    m_nextEdgeIdx   = 0;
    m_injectedEdges = 0;
    m_isHeld        = false;
    m_finishWaitNs  = 0;

    const int64_t holdNs  = static_cast<int64_t>(std::llround(m_holdMs * 1'000'000.0));
    const int64_t relNs   = static_cast<int64_t>(std::llround(m_releaseMs * 1'000'000.0));
    const int64_t cycleNs = holdNs + relNs;
    const int64_t t0Ns    = frameNowNs + 10'000'000LL; // start 10ms ahead cleanly in-stream

    m_schedule.clear();
    m_schedule.reserve(static_cast<size_t>(m_cycles) * 2u);

    auto quantize = [&](int64_t ns) -> int64_t {
        if (m_runUsesNanos) return ns;
        return (ns / 1'000'000LL) * 1'000'000LL;
    };

    for (int i = 0; i < m_cycles; ++i) {
        int64_t downEv  = quantize(t0Ns + static_cast<int64_t>(i) * cycleNs);
        int64_t upEv    = quantize(downEv + holdNs);
        size_t  idxDown = static_cast<size_t>(i) * 2u;
        size_t  idxUp   = idxDown + 1u;

        int64_t dDown = computeVirtualDelayNs(idxDown, m_simDelayP50Ms, m_simDelayP95Ms);
        int64_t dUp   = computeVirtualDelayNs(idxUp,   m_simDelayP50Ms, m_simDelayP95Ms);

        m_schedule.push_back(ScheduledEdge{ downEv, downEv + dDown, true });
        m_schedule.push_back(ScheduledEdge{ upEv,   upEv   + dUp,   false });
    }

    bmi::physics::AndroidSimClock::get().setSyntheticInputActive(true);
    TraceCollector::get().startInternal();
    m_state = WaveRunState::Running;
    log::info("BMI WaveRunner: Virtual Kernel injection started ({} edges)", m_schedule.size());
}

void WaveRunner::emitButton(PlayLayer* pl, bool push, int64_t eventNs) {
    if (!pl) return;
    double tsVal  = (static_cast<double>(eventNs) / 1e9) * getAndroidTimestampFactor();
    size_t before = pl->m_queuedButtons.size();
    pl->queueButton(static_cast<int>(PlayerButton::Jump), push, false, tsVal);
    if (pl->m_queuedButtons.size() > before) {
        pl->m_queuedButtons.back().m_timestamp = tsVal;
    }
}

void WaveRunner::onFrameStart(PlayLayer* pl, int64_t frameNowNs) {
    if (!isBusy()) return;

    bool activePlay = pl && !pl->m_isPaused && !pl->m_hasCompletedLevel && !pl->m_playerDied;

    if (m_state == WaveRunState::Armed) {
        if (activePlay) {
            m_warmupEndNs = frameNowNs + 500'000'000LL;
            m_state = WaveRunState::Warmup;
            log::info("BMI WaveRunner: PlayLayer active, warming up 0.5s...");
        }
        return;
    }

    if (m_state == WaveRunState::Warmup) {
        if (!activePlay) {
            m_state = WaveRunState::Armed;
            return;
        }
        if (frameNowNs >= m_warmupEndNs) {
            beginInjection(frameNowNs);
        }
        return;
    }

    if (m_state == WaveRunState::Running) {
        if (!pl || pl->m_isPaused || pl->m_hasCompletedLevel) {
            finalize(pl, false, true, frameNowNs);
            return;
        }
        if (pl->m_playerDied) {
            finalize(pl, true, false, frameNowNs);
            return;
        }

        while (m_nextEdgeIdx < m_schedule.size() && m_schedule[m_nextEdgeIdx].deliverNs <= frameNowNs) {
            auto const& edge = m_schedule[m_nextEdgeIdx];
            emitButton(pl, edge.push, edge.eventNs);
            m_isHeld = edge.push;
            m_injectedEdges++;
            m_nextEdgeIdx++;
        }

        if (m_nextEdgeIdx >= m_schedule.size()) {
            if (m_finishWaitNs == 0) {
                m_finishWaitNs = frameNowNs + 80'000'000LL;
            } else if (frameNowNs >= m_finishWaitNs) {
                finalize(pl, false, false, frameNowNs);
            }
        }
    }
}

void WaveRunner::finalize(PlayLayer* pl, bool abortedByDeath, bool abortedByPause, int64_t frameNowNs) {
    if (m_isHeld && pl) {
        emitButton(pl, false, frameNowNs);
    }
    m_isHeld = false;
    m_schedule.clear();

    bmi::physics::AndroidSimClock::get().setSyntheticInputActive(false);

    std::vector<TraceEvent> events;
    std::vector<TraceFrame> frames;
    TraceCollector::get().stopInternal(events, frames);

    auto endSync = bmi::sync::FramePacer::get().snapshot();
    auto& cfg    = bmi::core::Config::get();

    WaveTestResult res{};
    res.preset         = m_runPreset;
    res.deliveryMode   = m_runDelivery;
    res.usesNanos      = m_runUsesNanos;
    res.simDelayP50Ms  = m_simDelayP50Ms;
    res.simDelayP95Ms  = m_simDelayP95Ms;
    res.holdMs         = m_holdMs;
    res.releaseMs      = m_releaseMs;
    res.plannedCycles  = m_cycles;
    res.injectedEdges  = m_injectedEdges;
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

    double upDySum = 0.0, dnDySum = 0.0;
    int    upCnt   = 0,   dnCnt   = 0;
    double firstPeakY = 0.0, lastPeakY = 0.0;
    bool   haveFirstPeak = false;

    for (size_t i = 0; i < events.size(); ++i) {
        auto const& e = events[i];
        if (e.clamped) res.clampedEvents++;
        double e2e = (e.tExec - e.tEv) * 1000.0;
        double r2e = (e.tExec - e.tRx) * 1000.0;
        if (e2e >= 0.0 && e2e < 200.0) evToExecMs.push_back(e2e);
        if (r2e >= 0.0 && r2e < 200.0) rxToExecMs.push_back(r2e);

        if (i > 0) {
            auto const& prev = events[i - 1];
            if (prev.push == 1 && e.push == 0) {
                upDySum += static_cast<double>(e.py - prev.py);
                upCnt++;
                if (!haveFirstPeak) {
                    firstPeakY    = static_cast<double>(e.py);
                    haveFirstPeak = true;
                }
                lastPeakY = static_cast<double>(e.py);
            } else if (prev.push == 0 && e.push == 1) {
                dnDySum += static_cast<double>(e.py - prev.py);
                dnCnt++;
            }
        }
    }

    if (upCnt >= 4 && dnCnt >= 4) {
        res.hasWaveCoords = true;
        res.netDyPerCycle = (upDySum / static_cast<double>(upCnt)) + (dnDySum / static_cast<double>(dnCnt));
        res.peakDriftY    = lastPeakY - firstPeakY;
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
        res.verdict = ProbeVerdict::Red;
        res.summary = "Virtual Kernel events were not executed by PlayLayer. Try again in an active level.";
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

    // Always write completed test results to diagnostic log (even when Debug Telemetry Logging is OFF)
    log::info(
        "\n=== BMI Diagnostic Test Result: Virtual Kernel Wave ===\n"
        "  Preset/Mode     : {} [hold={}ms, rel={}ms, cycles={}] | {} ({})\n"
        "  Edges           : inj={} | exec={} | clamped={} ({:.2f}%)\n"
        "  Event -> Exec   : p50={:.2f} ms | p95={:.2f} ms | max={:.2f} ms\n"
        "  Wave Symmetry   : net_dY/cycle={:+.4f} | peakDriftY={:+.2f} units\n"
        "  Frame & Clock   : avg={:.2f} FPS (dt95={:.2f}ms, max={:.2f}ms) | max|phaseErr|={:.2f}ms | resyncs={}\n"
        "  Sync Deltas     : LatchMiss={} Overruns={} Drains={}\n"
        "  Note            : {}",
        wavePresetName(res.preset),
        formatWaveDurationMs(res.holdMs, res.usesNanos),
        formatWaveDurationMs(res.releaseMs, res.usesNanos),
        res.plannedCycles,
        waveDeliveryModeName(res.deliveryMode),
        res.usesNanos ? "ns" : "1ms",
        res.injectedEdges, res.executedEvents, res.clampedEvents, res.clampedPct,
        res.evToExecP50Ms, res.evToExecP95Ms, res.evToExecMaxMs,
        res.netDyPerCycle, res.peakDriftY,
        res.avgFps, res.dtP95Ms, res.dtMaxMs, res.phaseErrMaxMs, res.resyncCount,
        res.latchMissDelta, res.overrunDelta, res.drainDelta,
        res.summary
    );
}

} // namespace bmi::bench
