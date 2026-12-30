#include "wave_runner.hpp"
#include "../platform/android/jni_env.hpp"
#include "../platform/android/touch_bridge.hpp"
#include <chrono>
#include <time.h>
#include "trace_collector.hpp"
#include "../core/clock.hpp"
#include "../core/config.hpp"
#include "../core/limits.hpp"
#include "../core/status.hpp"
#include "../physics/sim_clock.hpp"
#include <Geode/Geode.hpp>
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <Geode/binding/PlayerObject.hpp>
#include <Geode/modify/HardStreak.hpp>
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

struct OlsResult {
    double intercept = 0.0;
    double slope     = 0.0;
};

OlsResult olsLine(const std::vector<double>& xs, const std::vector<double>& ys) {
    const size_t n = std::min(xs.size(), ys.size());
    if (n < 2) {
        return OlsResult{ (n == 1) ? ys[0] : 0.0, 0.0 };
    }
    double sx = 0.0, sy = 0.0;
    for (size_t i = 0; i < n; ++i) {
        sx += xs[i];
        sy += ys[i];
    }
    const double mx = sx / static_cast<double>(n);
    const double my = sy / static_cast<double>(n);
    double num = 0.0, den = 0.0;
    for (size_t i = 0; i < n; ++i) {
        double dx = xs[i] - mx;
        num += dx * (ys[i] - my);
        den += dx * dx;
    }
    double b = (den > 1e-12) ? (num / den) : 0.0;
    double a = my - b * mx;
    return OlsResult{ a, b };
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
    }
    return "Standard";
}

const char* waveDeliveryModeName(WaveDeliveryMode mode) {
    switch (mode) {
        case WaveDeliveryMode::Ideal:         return "Virtual Kernel (0 ms)";
        case WaveDeliveryMode::SensorProfile: return "Virtual Kernel (Sensor Profile)";
        case WaveDeliveryMode::UIThread:      return "UI Thread Pipeline (Android)";
    }
    return "Virtual Kernel";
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

    int d = static_cast<int>(mod->getSavedValue<int64_t>("wave-delivery-mode", 2));
    if (d < 0 || d > 2) d = 2;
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

    if (m_selDelivery == WaveDeliveryMode::UIThread &&
        !bmi::platform::TouchBridge::get().isReady()) {
        return false;
    }
    m_runPreset    = m_selPreset;
    m_runDelivery  = m_selDelivery;
    m_runUsesNanos = (m_runDelivery != WaveDeliveryMode::UIThread) && supportsNanosecondInput();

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

    if (m_runDelivery == WaveDeliveryMode::UIThread) {
        // Android MotionEvent.obtain() accepts whole-millisecond timestamps
        m_holdMs    = std::max(1.0, std::round(m_holdMs));
        m_releaseMs = std::max(1.0, std::round(m_releaseMs));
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
    m_injectedEdges.store(0, std::memory_order_relaxed);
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
    m_capturingTrail.store(false, std::memory_order_release);
    m_trailPoints.clear();
    m_frameSamples.clear();
    m_frameDts.clear();
    stopUiWorker();
    if (!isBusy()) return;
    if (m_isHeld && m_runDelivery != WaveDeliveryMode::UIThread) {
        if (auto* pl = PlayLayer::get()) {
            emitButton(pl, false, bmi::clock::nowMonotonicNs());
        }
        m_isHeld = false;
    } else {
        m_isHeld = false;
    }
    bmi::physics::AndroidSimClock::get().setSyntheticInputActive(false);
    TraceCollector::get().cancelInternal();
    m_schedule.clear();
    m_state = WaveRunState::Idle;
    log::info("BMI WaveRunner: cancelled");
}

void WaveRunner::onTrailPoint(float x, float y) {
    if (!m_capturingTrail.load(std::memory_order_relaxed)) return;
    if (m_trailPoints.size() >= 100000u) return;
    m_trailPoints.push_back(TrailPoint{ x, y, m_injectedEdges.load(std::memory_order_relaxed) });
}

void WaveRunner::beginInjection(PlayLayer* pl, int64_t frameNowNs) {
    m_startSync        = bmi::sync::FramePacer::get().snapshot();
    m_nextEdgeIdx      = 0;
    m_injectedEdges.store(0, std::memory_order_relaxed);
    m_isHeld           = false;
    m_finishWaitNs     = 0;
    m_prevFrameNs      = frameNowNs;
    m_speedOrTwChanged = false;
    m_sizeChanged      = false;
    m_notWaveMode      = false;
    m_hasStartState    = false;

    m_trailPoints.clear();
    m_trailPoints.reserve(static_cast<size_t>(m_cycles) * 6u + 64u);
    m_frameSamples.clear();
    m_frameSamples.reserve(2048u);
    m_frameDts.clear();
    m_frameDts.reserve(2048u);

    if (pl && pl->m_player1) {
        auto* p1 = pl->m_player1;
        m_startSpeed    = p1->m_playerSpeed;
        m_startSize     = p1->m_vehicleSize;
        m_startTimewarp = pl->m_gameState.m_timeWarp;
        m_hasStartState = true;
        if (!p1->m_isDart) m_notWaveMode = true;
        // Seed initial position at inj=0 so Hold direction is unambiguous in both
        // turn-only and per-frame HardStreak::addPoint patterns (normal & upside-down gravity)
        m_trailPoints.push_back(TrailPoint{ p1->getPositionX(), p1->getPositionY(), 0 });
        m_frameSamples.push_back(FramePosSample{ frameNowNs, p1->getPositionX() });
    }

    const int64_t holdNs  = static_cast<int64_t>(std::llround(m_holdMs * 1'000'000.0));
    const int64_t relNs   = static_cast<int64_t>(std::llround(m_releaseMs * 1'000'000.0));
    const int64_t cycleNs = holdNs + relNs;
    const int64_t t0RawNs = frameNowNs + ((m_runDelivery == WaveDeliveryMode::UIThread) ? 16'000'000LL : 10'000'000LL);
    const int64_t t0Ns    = m_runUsesNanos ? t0RawNs : ((t0RawNs / 1'000'000LL) * 1'000'000LL);

    stopUiWorker();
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

        int64_t dDown = (m_runDelivery == WaveDeliveryMode::SensorProfile)
            ? computeVirtualDelayNs(idxDown, m_simDelayP50Ms, m_simDelayP95Ms)
            : 0LL;
        int64_t dUp   = (m_runDelivery == WaveDeliveryMode::SensorProfile)
            ? computeVirtualDelayNs(idxUp, m_simDelayP50Ms, m_simDelayP95Ms)
            : 0LL;

        m_schedule.push_back(ScheduledEdge{ downEv, downEv + dDown, true });
        m_schedule.push_back(ScheduledEdge{ upEv,   upEv   + dUp,   false });
    }

    bmi::physics::AndroidSimClock::get().setSyntheticInputActive(true);
    TraceCollector::get().startInternal();
    m_capturingTrail.store(true, std::memory_order_release);
    m_state = WaveRunState::Running;
    if (m_runDelivery == WaveDeliveryMode::UIThread) {
        startUiWorker();
        log::info("BMI WaveRunner: UI Thread Pipeline injection started ({} edges, 1ms MotionEvent API)", m_schedule.size());
    } else {
        log::info("BMI WaveRunner: Virtual Kernel injection started ({} edges)", m_schedule.size());
    }
}

void WaveRunner::startUiWorker() {
    stopUiWorker();
    m_uiWorkerStop.store(false, std::memory_order_release);
    m_uiWorkerDone.store(false, std::memory_order_release);
    m_uiWorker = std::thread([this]() { this->uiWorkerLoop(); });
}

void WaveRunner::stopUiWorker() {
    m_uiWorkerStop.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(m_uiWorkerMutex);
    }
    m_uiWorkerCv.notify_all();
    if (m_uiWorker.joinable()) {
        m_uiWorker.join();
    }
}

void WaveRunner::uiWorkerLoop() {
    // Hold one JniScope for the lifetime of this worker thread so every injectSyntheticTouch
    // reuses the attached JNIEnv with zero per-click attach/detach overhead.
    bmi::platform::JniScope threadJni;
    (void)bmi::clock::configureThreadTimerSlack();
    auto& bridge = bmi::platform::TouchBridge::get();

    // Far-right mid-height coordinate: avoids top-right Pause, PauseLayer center buttons,
    // bottom Practice buttons, and left-side mod overlays.
    constexpr float kNormX = 0.90f;
    constexpr float kNormY = 0.50f;

    bool    held       = false;
    int64_t lastDownMs = 0;

    for (size_t i = 0; i < m_schedule.size(); ++i) {
        if (m_uiWorkerStop.load(std::memory_order_acquire)) break;
        const auto& edge = m_schedule[i];

        // Coarse interruptible sleep until ~1.2 ms before target edge
        while (!m_uiWorkerStop.load(std::memory_order_acquire)) {
            int64_t nowNs = bmi::clock::nowMonotonicNs();
            int64_t remNs = edge.deliverNs - nowNs;
            if (remNs <= 1'200'000LL) break;
            int64_t waitNs = remNs - 1'000'000LL;
            std::unique_lock<std::mutex> lk(m_uiWorkerMutex);
            m_uiWorkerCv.wait_for(lk, std::chrono::nanoseconds(waitNs), [this]() {
                return m_uiWorkerStop.load(std::memory_order_acquire);
            });
        }
        if (m_uiWorkerStop.load(std::memory_order_acquire)) break;

        // Fine CLOCK_MONOTONIC sleep for the final <= 1.2 ms
        int64_t nowNs = bmi::clock::nowMonotonicNs();
        if (edge.deliverNs > nowNs) {
            timespec ts{};
            ts.tv_sec  = static_cast<time_t>(edge.deliverNs / 1'000'000'000LL);
            ts.tv_nsec = static_cast<long>(edge.deliverNs % 1'000'000'000LL);
            while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr) == EINTR) {
                if (m_uiWorkerStop.load(std::memory_order_acquire) || bmi::clock::nowMonotonicNs() >= edge.deliverNs) break;
            }
        }
        if (m_uiWorkerStop.load(std::memory_order_acquire)) break;

        const int64_t evMs = edge.eventNs / 1'000'000LL;
        if (edge.push) {
            lastDownMs = evMs;
            bridge.injectSyntheticTouch(0, kNormX, kNormY, lastDownMs, evMs);
            held = true;
        } else {
            int64_t dtMs = (lastDownMs > 0) ? lastDownMs : evMs;
            bridge.injectSyntheticTouch(1, kNormX, kNormY, dtMs, evMs);
            held = false;
        }
        m_injectedEdges.fetch_add(1, std::memory_order_relaxed);
    }

    if (held) {
        int64_t nowMs = bmi::clock::nowMonotonicNs() / 1'000'000LL;
        int64_t dtMs  = (lastDownMs > 0) ? lastDownMs : nowMs;
        bridge.injectSyntheticTouch(1, kNormX, kNormY, dtMs, nowMs);
    }
    m_uiWorkerDone.store(true, std::memory_order_release);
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
            beginInjection(pl, frameNowNs);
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

        // Capture real wall-clock frame dt & track state in ALL modes (including Vanilla / CoS)
        if (m_prevFrameNs > 0) {
            double dtMs = static_cast<double>(frameNowNs - m_prevFrameNs) / 1e6;
            if (dtMs > 0.1 && dtMs < 200.0 && m_frameDts.size() < 30000u) {
                m_frameDts.push_back(dtMs);
            }
        }
        m_prevFrameNs = frameNowNs;

        if (pl->m_player1) {
            auto* p1 = pl->m_player1;
            if (m_frameSamples.size() < 30000u) {
                m_frameSamples.push_back(FramePosSample{ frameNowNs, p1->getPositionX() });
            }
            if (!p1->m_isDart) m_notWaveMode = true;
            if (m_hasStartState) {
                if (std::abs(p1->m_playerSpeed - m_startSpeed) > 1e-3f ||
                    std::abs(pl->m_gameState.m_timeWarp - m_startTimewarp) > 1e-3f) {
                    m_speedOrTwChanged = true;
                }
                if (std::abs(p1->m_vehicleSize - m_startSize) > 1e-3f) {
                    m_sizeChanged = true;
                }
            }
        }

        if (m_runDelivery == WaveDeliveryMode::UIThread) {
            if (m_uiWorkerDone.load(std::memory_order_acquire)) {
                if (m_finishWaitNs == 0) {
                    m_finishWaitNs = frameNowNs + 120'000'000LL;
                } else if (frameNowNs >= m_finishWaitNs) {
                    finalize(pl, false, false, frameNowNs);
                }
            }
        } else {
            while (m_nextEdgeIdx < m_schedule.size() && m_schedule[m_nextEdgeIdx].deliverNs <= frameNowNs) {
                auto const& edge = m_schedule[m_nextEdgeIdx];
                emitButton(pl, edge.push, edge.eventNs);
                m_isHeld = edge.push;
                m_injectedEdges.fetch_add(1, std::memory_order_relaxed);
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
}

void WaveRunner::finalize(PlayLayer* pl, bool abortedByDeath, bool abortedByPause, int64_t frameNowNs) {
    m_capturingTrail.store(false, std::memory_order_release);
    stopUiWorker();
    if (m_isHeld && pl && m_runDelivery != WaveDeliveryMode::UIThread) {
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
    res.preset             = m_runPreset;
    res.deliveryMode       = m_runDelivery;
    res.usesNanos          = m_runUsesNanos;
    res.simDelayP50Ms      = m_simDelayP50Ms;
    res.simDelayP95Ms      = m_simDelayP95Ms;
    res.holdMs             = m_holdMs;
    res.releaseMs          = m_releaseMs;
    res.plannedCycles      = m_cycles;
    res.injectedEdges      = m_injectedEdges.load(std::memory_order_relaxed);
    res.executedEvents     = static_cast<int>(events.size());
    res.abortedByDeath     = abortedByDeath;
    res.abortedByPause     = abortedByPause;
    res.cbfModEnabled      = cfg.cbfEnabled.load(std::memory_order_relaxed);
    res.cbfWasActive       = res.cbfModEnabled &&
                             cfg.precisionFix.load(std::memory_order_relaxed);
    res.clickOnStepsActive = cfg.cbfEnabled.load(std::memory_order_relaxed) &&
                             cfg.clickOnSteps.load(std::memory_order_relaxed);
    res.speedOrTwChanged   = m_speedOrTwChanged;
    res.sizeChanged        = m_sizeChanged;
    res.notWaveMode        = m_notWaveMode;

    const int64_t holdNs = static_cast<int64_t>(std::llround(m_holdMs * 1'000'000.0));
    const int64_t relNs  = static_cast<int64_t>(std::llround(m_releaseMs * 1'000'000.0));
    res.isSymmetricPreset = (holdNs == relNs);

    res.hwHz           = endSync.hwHz;
    res.latchMissDelta = std::max(0, endSync.latchMissCnt - m_startSync.latchMissCnt);
    res.overrunDelta   = std::max(0, endSync.overrunCnt - m_startSync.overrunCnt);
    res.drainDelta     = std::max(0, endSync.drainCnt - m_startSync.drainCnt);
    res.a2pMs          = endSync.a2pMs;
    res.l2pMs          = endSync.l2pMs;
    res.waitMs         = endSync.waitMs;

    // --- A. SimClock / CBF trace events (when Precision Fix is active) ---
    std::vector<double> evToExecMs;
    std::vector<double> rxToExecMs;
    evToExecMs.reserve(events.size());
    rxToExecMs.reserve(events.size());

    for (size_t i = 0; i < events.size(); ++i) {
        auto const& e = events[i];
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

    // --- B. Frame pacing & SimClock metrics (works in ALL modes) ---
    for (auto const& f : frames) {
        if (f.resync) res.resyncCount++;
        double absErr = std::abs(f.phaseErrMs);
        if (absErr > res.phaseErrMaxMs) res.phaseErrMaxMs = absErr;
    }

    std::vector<double> dts = m_frameDts;
    if (dts.empty()) {
        dts.reserve(frames.size());
        for (auto const& f : frames) {
            if (f.dtRealMs > 0.1 && f.dtRealMs < 200.0) dts.push_back(f.dtRealMs);
        }
    }
    res.frameCount = static_cast<int>(dts.size());
    if (!dts.empty()) {
        double dtSum = 0.0;
        for (double d : dts) dtSum += d;
        double avgDt = dtSum / static_cast<double>(dts.size());
        res.avgFps   = (avgDt > 0.0) ? (1000.0 / avgDt) : 0.0;

        // 0.25s sliding-window minimum FPS (matches real FPS counters, ignores 1-frame blips)
        double minWinFps = res.avgFps;
        double winMs     = 0.0;
        size_t j         = 0;
        for (size_t i = 0; i < dts.size(); ++i) {
            winMs += dts[i];
            while (j < i && (winMs - dts[j]) >= 250.0) {
                winMs -= dts[j];
                j++;
            }
            if (winMs >= 250.0) {
                double fpsW = static_cast<double>(i - j + 1) * 1000.0 / winMs;
                if (fpsW < minWinFps) minWinFps = fpsW;
            }
        }
        res.minFps = minWinFps;

        std::sort(dts.begin(), dts.end());
        res.dtP95Ms = percentile(dts, 0.95);
        res.dtMaxMs = dts.back();

        // 1% low FPS (average of slowest 1% frames)
        size_t lowCnt = std::max<size_t>(1, static_cast<size_t>(std::llround(static_cast<double>(dts.size()) * 0.01)));
        double lowSum = 0.0;
        for (size_t k = dts.size() - lowCnt; k < dts.size(); ++k) lowSum += dts[k];
        double lowAvgDt = lowSum / static_cast<double>(lowCnt);
        res.low1Fps = (lowAvgDt > 0.0) ? (1000.0 / lowAvgDt) : 0.0;
    }

    // --- C. Stage 1: Exact HardStreak wave leg analysis (all modes, trimmed ends) ---
    if (!res.notWaveMode && !res.speedOrTwChanged && m_trailPoints.size() >= 6 && m_frameSamples.size() >= 4) {
        // 1. Horizontal speed vx (units/ms) via OLS on (t_ms, x)
        std::vector<double> fTs;
        std::vector<double> fXs;
        fTs.reserve(m_frameSamples.size());
        fXs.reserve(m_frameSamples.size());
        const int64_t tBaseNs = m_frameSamples.front().tNs;
        for (auto const& s : m_frameSamples) {
            fTs.push_back(static_cast<double>(s.tNs - tBaseNs) / 1e6);
            fXs.push_back(static_cast<double>(s.x));
        }
        const double vxUnitsPerMs = olsLine(fTs, fXs).slope;

        if (vxUnitsPerMs > 1e-4) {
            struct WaveLeg {
                double x0       = 0.0;
                double y0       = 0.0;
                double x1       = 0.0;
                double y1       = 0.0;
                int    dir      = 0; // +1 UP, -1 DN, 0 FLAT
                int    startInj = 0;
            };

            std::vector<WaveLeg> legs;
            legs.reserve(static_cast<size_t>(m_cycles) * 2u + 8u);

            double prevX = static_cast<double>(m_trailPoints[0].x);
            double prevY = static_cast<double>(m_trailPoints[0].y);
            int    prevInj = m_trailPoints[0].injectedEdges;

            for (size_t i = 1; i < m_trailPoints.size(); ++i) {
                double curX = static_cast<double>(m_trailPoints[i].x);
                double curY = static_cast<double>(m_trailPoints[i].y);
                int    curInj = m_trailPoints[i].injectedEdges;
                double dx = curX - prevX;
                if (dx < 0.02) {
                    // Absorb tiny float32 micro-steps without advancing anchor
                    if (dx < -1.0) break; // unexpected teleport/reset
                    continue;
                }
                double dy = curY - prevY;
                double slope = dy / dx;
                int dir = (slope > 0.35) ? 1 : ((slope < -0.35) ? -1 : 0);

                if (!legs.empty() && legs.back().dir == dir) {
                    legs.back().x1 = curX;
                    legs.back().y1 = curY;
                } else {
                    legs.push_back(WaveLeg{ prevX, prevY, curX, curY, dir, prevInj });
                }
                prevX   = curX;
                prevY   = curY;
                prevInj = curInj;
            }

            // Determine holdDir (+1 normal gravity, -1 upside-down):
            // first non-zero direction change after Edge 0 (startInj >= 1)
            int holdDir = 1;
            for (size_t i = 1; i < legs.size(); ++i) {
                if (legs[i].dir != 0 && legs[i].startInj >= 1 && legs[i].dir != legs[i - 1].dir) {
                    holdDir = legs[i].dir;
                    break;
                }
            }

            // Detect real floor/ceiling slides strictly between first and last active turns
            int firstDiag = -1;
            int lastDiag  = -1;
            for (size_t i = 1; i + 1 < legs.size(); ++i) {
                if (legs[i].dir != 0 && legs[i].startInj >= 1) {
                    firstDiag = static_cast<int>(i);
                    break;
                }
            }
            for (int i = static_cast<int>(legs.size()) - 2; i >= 1; --i) {
                if (legs[static_cast<size_t>(i)].dir != 0) {
                    lastDiag = i;
                    break;
                }
            }
            if (firstDiag != -1 && lastDiag > firstDiag) {
                for (int i = firstDiag; i <= lastDiag; ++i) {
                    auto const& lg = legs[static_cast<size_t>(i)];
                    if (lg.dir == 0 && (lg.x1 - lg.x0) >= 0.5) {
                        res.touchedBoundary = true;
                        break;
                    }
                }
            }

            // Extract clean interior diagonal legs (preceded & followed by opposite diagonal leg)
            std::vector<WaveLeg> clean;
            clean.reserve(legs.size());
            for (size_t i = 1; i + 1 < legs.size(); ++i) {
                int d = legs[i].dir;
                if (d != 0 && legs[i - 1].dir == -d && legs[i + 1].dir == -d) {
                    clean.push_back(legs[i]);
                }
            }

            // Trim first & last clicks (2 each side if >= 10, else 1 each side if >= 6)
            size_t trim = (clean.size() >= 10) ? 2u : ((clean.size() >= 6) ? 1u : 0u);
            if (clean.size() >= trim * 2u + 4u) {
                const size_t iStart = trim;
                const size_t iEnd   = clean.size() - trim;

                std::vector<double> allAbsErr;
                std::vector<double> holdAbsErr;
                std::vector<double> relAbsErr;
                std::vector<double> peaksY;
                std::vector<double> troughsY;
                allAbsErr.reserve(iEnd - iStart);
                holdAbsErr.reserve((iEnd - iStart) / 2u + 2u);
                relAbsErr.reserve((iEnd - iStart) / 2u + 2u);
                peaksY.reserve((iEnd - iStart) / 2u + 2u);
                troughsY.reserve((iEnd - iStart) / 2u + 2u);

                double holdSumMs = 0.0;
                double relSumMs  = 0.0;
                int    holdCnt   = 0;
                int    relCnt    = 0;

                for (size_t i = iStart; i < iEnd; ++i) {
                    auto const& lg = clean[i];
                    double durMs = (lg.x1 - lg.x0) / vxUnitsPerMs;
                    if (lg.dir == holdDir) {
                        holdSumMs += durMs;
                        holdCnt++;
                        double ae = std::abs(durMs - m_holdMs);
                        holdAbsErr.push_back(ae);
                        allAbsErr.push_back(ae);
                    } else {
                        relSumMs += durMs;
                        relCnt++;
                        double ae = std::abs(durMs - m_releaseMs);
                        relAbsErr.push_back(ae);
                        allAbsErr.push_back(ae);
                    }

                    // Peak = top corner (end of UP +1 leg); Trough = bottom corner (end of DN -1 leg)
                    if (lg.dir == 1) peaksY.push_back(lg.y1);
                    else             troughsY.push_back(lg.y1);
                }

                if (!allAbsErr.empty() && holdCnt >= 2 && relCnt >= 2) {
                    std::sort(allAbsErr.begin(), allAbsErr.end());
                    std::sort(holdAbsErr.begin(), holdAbsErr.end());
                    std::sort(relAbsErr.begin(), relAbsErr.end());

                    res.hasClickTiming   = true;
                    res.trimmedClicks    = static_cast<int>(iEnd - iStart);
                    res.holdLegsCount    = holdCnt;
                    res.releaseLegsCount = relCnt;
                    res.clickErrP50Ms    = percentile(allAbsErr, 0.50);
                    res.clickErrP95Ms    = percentile(allAbsErr, 0.95);
                    res.clickErrMaxMs    = allAbsErr.back();
                    res.holdAvgMs        = holdSumMs / static_cast<double>(holdCnt);
                    res.holdErrP95Ms     = percentile(holdAbsErr, 0.95);
                    res.releaseAvgMs     = relSumMs / static_cast<double>(relCnt);
                    res.releaseErrP95Ms  = percentile(relAbsErr, 0.95);
                    res.biasMs           = (res.holdAvgMs - m_holdMs) - (res.releaseAvgMs - m_releaseMs);
                }

                if (!res.sizeChanged && peaksY.size() >= 3 && troughsY.size() >= 3) {
                    auto evalSeries = [](const std::vector<double>& ys) -> std::pair<double, double> {
                        std::vector<double> ks(ys.size());
                        for (size_t k = 0; k < ys.size(); ++k) ks[k] = static_cast<double>(k);
                        auto fit = olsLine(ks, ys);
                        double rMin = 1e18, rMax = -1e18;
                        for (size_t k = 0; k < ys.size(); ++k) {
                            double r = ys[k] - (fit.intercept + fit.slope * ks[k]);
                            if (r < rMin) rMin = r;
                            if (r > rMax) rMax = r;
                        }
                        return { fit.slope, (rMax - rMin) / 30.0 };
                    };

                    auto [slopeP, wobP] = evalSeries(peaksY);
                    auto [slopeT, wobT] = evalSeries(troughsY);

                    res.hasWaveGeometry  = true;
                    res.waveWobbleBlocks = std::max(wobP, wobT);

                    if (res.isSymmetricPreset) {
                        res.hasDriftBlocks  = true;
                        res.driftRefClicks  = std::min(200, static_cast<int>(iEnd - iStart));
                        double slopePerCyc  = 0.5 * (slopeP + slopeT);
                        res.waveDriftBlocks = (slopePerCyc * (static_cast<double>(res.driftRefClicks) / 2.0)) / 30.0;
                    }
                }
            }
        }
    }

    m_trailPoints.clear();
    m_frameSamples.clear();
    m_frameDts.clear();

    res.valid = (res.injectedEdges >= 4);

    // --- D. Stage 2: Objective Dual-Axis Evaluation (Input & Frames independently) ---
    auto verdictRank = [](ProbeVerdict v) -> int {
        switch (v) {
            case ProbeVerdict::None:    return 0;
            case ProbeVerdict::Perfect: return 1;
            case ProbeVerdict::Green:   return 2;
            case ProbeVerdict::Yellow:  return 3;
            case ProbeVerdict::Red:     return 4;
        }
        return 0;
    };
    auto shortVerdict = [](ProbeVerdict v) -> const char* {
        switch (v) {
            case ProbeVerdict::None:    return "N/A";
            case ProbeVerdict::Perfect: return "PERFECT";
            case ProbeVerdict::Green:   return "GOOD";
            case ProbeVerdict::Yellow:  return "WARN";
            case ProbeVerdict::Red:     return "ISSUE";
        }
        return "N/A";
    };
    auto joinReasons = [](const std::vector<std::string>& items) -> std::string {
        std::string out;
        for (size_t i = 0; i < items.size(); ++i) {
            if (i > 0) out += ", ";
            out += items[i];
        }
        return out;
    };

    // 1. Input Status
    if (abortedByPause) {
        res.inputVerdict = ProbeVerdict::Yellow;
        res.inputReason  = "Test stopped early (paused or exited level)";
    } else if (abortedByDeath) {
        res.inputVerdict = ProbeVerdict::Yellow;
        res.inputReason  = "Player died before test finished";
    } else if (res.notWaveMode) {
        res.inputVerdict = ProbeVerdict::Yellow;
        res.inputReason  = "Not in Wave mode";
    } else if (res.speedOrTwChanged) {
        res.inputVerdict = ProbeVerdict::Yellow;
        res.inputReason  = "Speed or Timewarp changed mid-test";
    } else if (res.sizeChanged) {
        res.inputVerdict = ProbeVerdict::Yellow;
        res.inputReason  = "Wave size (mini/normal) changed mid-test";
    } else if (res.touchedBoundary) {
        res.inputVerdict = ProbeVerdict::Yellow;
        res.inputReason  = "Wave touched floor or ceiling";
    } else if (res.cbfWasActive && res.executedEvents < 4) {
        res.inputVerdict = ProbeVerdict::Red;
        res.inputReason  = "Synthetic inputs were not processed by PlayLayer";
    } else if (!res.hasClickTiming || res.trimmedClicks < 4) {
        res.inputVerdict = ProbeVerdict::Red;
        res.inputReason  = "Not enough clean wave clicks captured";
    } else {
        const double phaseP95 = std::max(res.holdErrP95Ms, res.releaseErrP95Ms);
        const double absBias  = std::abs(res.biasMs);
        const double wobble   = res.hasWaveGeometry ? res.waveWobbleBlocks : 0.0;
        const double absDrift = res.hasDriftBlocks ? std::abs(res.waveDriftBlocks) : 0.0;

        const bool clockPerfect = !res.cbfWasActive || (res.clampedEvents == 0 && res.resyncCount == 0);
        const bool clockGood    = !res.cbfWasActive ||
                                  (res.resyncCount == 0 &&
                                   (res.clampedEvents == 0 ||
                                    (res.clampedPct <= 0.5 && res.clickErrMaxMs <= 0.35)));
        const bool clockWarn    = !res.cbfWasActive || (res.clampedPct <= 3.0 && res.resyncCount <= 1);

        const bool inputPerfect = clockPerfect &&
                                  (phaseP95 <= 0.05) &&
                                  (res.clickErrMaxMs <= 0.15) &&
                                  (absBias <= 0.05) &&
                                  (!res.hasWaveGeometry || wobble <= 0.02) &&
                                  (!res.hasDriftBlocks || absDrift <= 0.03);

        const bool inputGood = clockGood &&
                               (phaseP95 <= 0.35) &&
                               (res.clickErrMaxMs <= 1.00) &&
                               (absBias <= 0.25) &&
                               (!res.hasWaveGeometry || wobble <= 0.10) &&
                               (!res.hasDriftBlocks || absDrift <= 0.15);

        const bool inputWarn = clockWarn &&
                               (phaseP95 <= 4.50) &&
                               (absBias <= 1.00) &&
                               (!res.hasWaveGeometry || wobble <= 0.40) &&
                               (!res.hasDriftBlocks || absDrift <= 0.50);

        if (inputPerfect) {
            res.inputVerdict = ProbeVerdict::Perfect;
            res.inputReason  = res.cbfWasActive
                ? "Zero-clamp sub-tick precision"
                : "Zero-jitter input timing";
        } else if (inputGood) {
            res.inputVerdict = ProbeVerdict::Green;
            if (!res.cbfModEnabled) {
                res.inputReason = "Clean input timing (Vanilla)";
            } else if (res.clickOnStepsActive) {
                res.inputReason = "Clean 240 TPS timing (Click on Steps)";
            } else if (res.cbfWasActive) {
                res.inputReason = "Clean sub-tick input timing";
            } else {
                res.inputReason = "Clean input timing (Stock CBF)";
            }
        } else {
            res.inputVerdict = inputWarn ? ProbeVerdict::Yellow : ProbeVerdict::Red;
            std::vector<std::string> reasons;
            if (res.cbfWasActive && !clockGood && res.clampedEvents > 0) {
                reasons.push_back(fmt::format("clamped {:.1f}%", res.clampedPct));
            }
            if (res.cbfWasActive && res.resyncCount > 0) {
                reasons.push_back(fmt::format("resyncs={}", res.resyncCount));
            }
            if (phaseP95 > 0.35) {
                std::string s = fmt::format("click err p95={:.2f}ms", phaseP95);
                if (res.clickOnStepsActive) s += " [CoS 240 TPS]";
                reasons.push_back(std::move(s));
            } else if (res.clickErrMaxMs > 1.00) {
                reasons.push_back(fmt::format("click spike max={:.2f}ms", res.clickErrMaxMs));
            }
            if (absBias > 0.25) {
                reasons.push_back(fmt::format("bias={:+.2f}ms", res.biasMs));
            }
            if (res.hasWaveGeometry && wobble > 0.10) {
                reasons.push_back(fmt::format("wobble={:.2f}bl", wobble));
            }
            if (res.hasDriftBlocks && absDrift > 0.15) {
                reasons.push_back(fmt::format("drift={:+.2f}bl", res.waveDriftBlocks));
            }
            res.inputReason = reasons.empty() ? std::string("Input timing variance") : joinReasons(reasons);
        }
    }

    // 2. Frames Status (percentage-based, independent of run length & display Hz)
    const bool limitOn    = cfg.enableFpsLimit.load(std::memory_order_relaxed);
    const int  cfgTarget  = static_cast<int>(cfg.targetFps.load(std::memory_order_relaxed));
    res.targetFpsRef      = (limitOn && cfgTarget > 0) ? cfgTarget : res.hwHz;

    const double frameDenom = static_cast<double>(std::max(1, res.frameCount));
    res.overrunPct          = 100.0 * static_cast<double>(res.overrunDelta) / frameDenom;
    res.latchMissPct        = 100.0 * static_cast<double>(res.latchMissDelta) / frameDenom;
    res.fpsRatioPct         = (res.targetFpsRef > 0 && res.avgFps > 0.0)
                                ? (100.0 * res.avgFps / static_cast<double>(res.targetFpsRef))
                                : 100.0;

    if (res.frameCount < 10) {
        res.framesVerdict = ProbeVerdict::Yellow;
        res.framesReason  = "Too few frames recorded";
    } else {
        const bool fpsPerfect    = (res.targetFpsRef <= 0) || (res.fpsRatioPct >= 99.0);
        const bool fpsGood       = (res.targetFpsRef <= 0) || (res.fpsRatioPct >= 97.0);
        const bool fpsWarn       = (res.targetFpsRef <= 0) || (res.fpsRatioPct >= 85.0);
        const bool framesPerfect = fpsPerfect && (res.overrunDelta == 0) && (res.latchMissDelta == 0);
        const bool framesGood    = fpsGood && (res.overrunPct <= 1.0) && (res.latchMissPct <= 1.0);
        const bool framesWarn    = fpsWarn && (res.overrunPct <= 30.0) && (res.latchMissPct <= 5.0);

        if (framesPerfect) {
            res.framesVerdict = ProbeVerdict::Perfect;
            res.framesReason  = "Zero-drop flawless pacing";
        } else if (framesGood) {
            res.framesVerdict = ProbeVerdict::Green;
            res.framesReason  = "Stable frame pacing";
        } else {
            res.framesVerdict = framesWarn ? ProbeVerdict::Yellow : ProbeVerdict::Red;
            std::vector<std::string> reasons;
            if (res.targetFpsRef > 0 && res.fpsRatioPct < 97.0) {
                reasons.push_back(fmt::format(
                    "avg {:.1f}/{} FPS ({:.0f}%)",
                    res.avgFps, res.targetFpsRef, res.fpsRatioPct
                ));
            }
            if (res.overrunPct > 1.0) {
                reasons.push_back(fmt::format("overruns {:.1f}%", res.overrunPct));
            }
            if (res.latchMissPct > 1.0) {
                reasons.push_back(fmt::format("VSync miss {:.1f}%", res.latchMissPct));
            }
            res.framesReason = reasons.empty() ? std::string("Frame pacing variance") : joinReasons(reasons);
        }
    }

    // Overall verdict = worst of (Input, Frames); summary = concise factual dual-axis line
    res.verdict = (verdictRank(res.inputVerdict) >= verdictRank(res.framesVerdict))
                    ? res.inputVerdict
                    : res.framesVerdict;
    res.summary = fmt::format(
        "Input: {} ({}) | Frames: {} ({})",
        shortVerdict(res.inputVerdict), res.inputReason,
        shortVerdict(res.framesVerdict), res.framesReason
    );

    m_lastResult = res;
    m_state      = WaveRunState::Finished;

    // Always write completed test results to diagnostic log (even when Debug Telemetry Logging is OFF)
    std::string driftLog = res.hasDriftBlocks
        ? fmt::format("{:+.3f} blocks (per {} clicks)", res.waveDriftBlocks, res.driftRefClicks)
        : (res.isSymmetricPreset ? std::string("N/A") : std::string("N/A (asymmetric hold/release)"));

    log::info(
        "\n=== BMI Diagnostic Test Result: {} ===\n"
        "  Input Status    : {} ({})\n"
        "  Frames Status   : {} ({})\n"
        "  Preset/Mode     : {} [hold={}ms, rel={}ms, cycles={}] | {} ({})\n"
        "  Edges           : inj={} | exec={} | clamped={} ({:.2f}%)\n"
        "  Click Error     : {} (n={}: p50={:.2f}ms p95={:.2f}ms max={:.2f}ms | UP p95={:.2f}ms DN p95={:.2f}ms | bias={:+.2f}ms)\n"
        "  Wave Geometry   : wobble={:.3f} blocks | drift={}\n"
        "  Track Flags     : speedOrTwChanged={} sizeChanged={} boundary={} notWave={}\n"
        "  Event -> Exec   : p50={:.2f} ms | p95={:.2f} ms | max={:.2f} ms\n"
        "  Frame & Clock   : avg={:.2f} / min={:.1f} / 1%low={:.1f} (tgt {} FPS, {:.1f}%, dt95={:.2f}ms, max={:.2f}ms, n={}) | max|phaseErr|={:.2f}ms | resyncs={}\n"
        "  Sync Deltas     : LatchMiss={} ({:.2f}%) | Overruns={} ({:.2f}%) | Drains={}",
        (res.deliveryMode == WaveDeliveryMode::UIThread) ? "UI Thread Pipeline Wave" : "Virtual Kernel Wave",
        shortVerdict(res.inputVerdict), res.inputReason,
        shortVerdict(res.framesVerdict), res.framesReason,
        wavePresetName(res.preset),
        formatWaveDurationMs(res.holdMs, res.usesNanos),
        formatWaveDurationMs(res.releaseMs, res.usesNanos),
        res.plannedCycles,
        waveDeliveryModeName(res.deliveryMode),
        res.usesNanos ? "ns" : "1ms",
        res.injectedEdges, res.executedEvents, res.clampedEvents, res.clampedPct,
        res.hasClickTiming ? "OK" : "N/A",
        res.trimmedClicks,
        res.clickErrP50Ms, res.clickErrP95Ms, res.clickErrMaxMs,
        res.holdErrP95Ms, res.releaseErrP95Ms, res.biasMs,
        res.waveWobbleBlocks, driftLog,
        res.speedOrTwChanged ? 1 : 0, res.sizeChanged ? 1 : 0,
        res.touchedBoundary ? 1 : 0, res.notWaveMode ? 1 : 0,
        res.evToExecP50Ms, res.evToExecP95Ms, res.evToExecMaxMs,
        res.avgFps, res.minFps, res.low1Fps, res.targetFpsRef, res.fpsRatioPct,
        res.dtP95Ms, res.dtMaxMs, res.frameCount, res.phaseErrMaxMs, res.resyncCount,
        res.latchMissDelta, res.latchMissPct,
        res.overrunDelta, res.overrunPct,
        res.drainDelta
    );
}
} // namespace bmi::bench

class $modify(BmiWaveTrailHook, HardStreak) {
    void addPoint(cocos2d::CCPoint point) {
        HardStreak::addPoint(point);
        if (bmi::bench::WaveRunner::get().isCapturingTrail()) {
            if (auto* pl = PlayLayer::get()) {
                if (pl->m_player1 && this == pl->m_player1->m_waveTrail) {
                    bmi::bench::WaveRunner::get().onTrailPoint(point.x, point.y);
                }
            }
        }
    }
};
