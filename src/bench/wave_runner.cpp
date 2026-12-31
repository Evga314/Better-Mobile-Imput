#include "wave_runner.hpp"
#include "live_runner.hpp"
#include "trace_collector.hpp"
#include "../platform/android/jni_env.hpp"
#include "../platform/android/touch_bridge.hpp"
#include "../core/clock.hpp"
#include "../core/config.hpp"
#include "../core/limits.hpp"
#include "../core/status.hpp"
#include "../physics/sim_clock.hpp"
#include <Geode/Geode.hpp>
#include <Geode/binding/PlayerObject.hpp>
#include <Geode/modify/HardStreak.hpp>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <time.h>
#include <vector>

using namespace geode::prelude;

namespace bmi::bench {

namespace {

constexpr const char* kWave1PLevelId = "154686609";
constexpr const char* kWave2PLevelId = "154880959";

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

struct SimpleTrailPt {
    float x = 0.f;
    float y = 0.f;
    int   injectedEdges = 0;
};

WaveTrackMetrics analyzeWaveTrail(
    const std::vector<SimpleTrailPt>& pts,
    double vxUnitsPerMs,
    double holdMs,
    double releaseMs,
    bool isSymmetricPreset,
    bool sizeChanged,
    int cyclesHint,
    int skipTransitionIdx // >= 0: skip single transition leg in 2P phase shift
) {
    WaveTrackMetrics m{};
    if (pts.size() < 6 || vxUnitsPerMs <= 1e-4) return m;

    struct WaveLeg {
        double x0       = 0.0;
        double y0       = 0.0;
        double x1       = 0.0;
        double y1       = 0.0;
        int    dir      = 0;
        int    startInj = 0;
    };

    std::vector<WaveLeg> legs;
    legs.reserve(static_cast<size_t>(cyclesHint) * 2u + 8u);

    double prevX   = static_cast<double>(pts[0].x);
    double prevY   = static_cast<double>(pts[0].y);
    int    prevInj = pts[0].injectedEdges;

    for (size_t i = 1; i < pts.size(); ++i) {
        double curX   = static_cast<double>(pts[i].x);
        double curY   = static_cast<double>(pts[i].y);
        int    curInj = pts[i].injectedEdges;
        double dx     = curX - prevX;
        if (dx < 0.02) {
            if (dx < -1.0) break;
            continue;
        }
        double slope = (curY - prevY) / dx;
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

    int holdDir = 1;
    for (size_t i = 1; i < legs.size(); ++i) {
        if (legs[i].dir != 0 && legs[i].startInj >= 1 && legs[i].dir != legs[i - 1].dir) {
            holdDir = legs[i].dir;
            break;
        }
    }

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
                m.touchedBoundary = true;
                break;
            }
        }
    }

    std::vector<WaveLeg> clean;
    clean.reserve(legs.size());
    for (size_t i = 1; i + 1 < legs.size(); ++i) {
        int d = legs[i].dir;
        if (d != 0 && legs[i - 1].dir == -d && legs[i + 1].dir == -d) {
            clean.push_back(legs[i]);
        }
    }

    size_t trim = (clean.size() >= 10) ? 2u : ((clean.size() >= 6) ? 1u : 0u);
    if (clean.size() < trim * 2u + 4u) return m;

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
        // In 2P mode, P2 intentionally has one elongated release leg at the sync -> phase-shift boundary
        if (skipTransitionIdx >= 0) {
            int dist = std::abs(static_cast<int>(i) - skipTransitionIdx);
            if (dist <= 1) continue;
        }
        auto const& lg = clean[i];
        double durMs = (lg.x1 - lg.x0) / vxUnitsPerMs;
        if (lg.dir == holdDir) {
            holdSumMs += durMs;
            holdCnt++;
            double ae = std::abs(durMs - holdMs);
            holdAbsErr.push_back(ae);
            allAbsErr.push_back(ae);
        } else {
            relSumMs += durMs;
            relCnt++;
            double ae = std::abs(durMs - releaseMs);
            relAbsErr.push_back(ae);
            allAbsErr.push_back(ae);
        }

        if (lg.dir == 1) peaksY.push_back(lg.y1);
        else             troughsY.push_back(lg.y1);
    }

    if (!allAbsErr.empty() && holdCnt >= 2 && relCnt >= 2) {
        std::sort(allAbsErr.begin(), allAbsErr.end());
        std::sort(holdAbsErr.begin(), holdAbsErr.end());
        std::sort(relAbsErr.begin(), relAbsErr.end());

        m.hasClickTiming   = true;
        m.trimmedClicks    = static_cast<int>(allAbsErr.size());
        m.holdLegsCount    = holdCnt;
        m.releaseLegsCount = relCnt;
        m.clickErrP50Ms    = percentile(allAbsErr, 0.50);
        m.clickErrP95Ms    = percentile(allAbsErr, 0.95);
        m.clickErrMaxMs    = allAbsErr.back();
        m.holdAvgMs        = holdSumMs / static_cast<double>(holdCnt);
        m.holdErrP95Ms     = percentile(holdAbsErr, 0.95);
        m.releaseAvgMs     = relSumMs / static_cast<double>(relCnt);
        m.releaseErrP95Ms  = percentile(relAbsErr, 0.95);
        m.biasMs           = (m.holdAvgMs - holdMs) - (m.releaseAvgMs - releaseMs);
    }

    if (!sizeChanged && peaksY.size() >= 3 && troughsY.size() >= 3) {
        // When P2 had a phase-shift step mid-run, evaluate wobble/drift on the longer uniform half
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

        if (skipTransitionIdx >= 0 && peaksY.size() >= 8 && troughsY.size() >= 8) {
            size_t halfP = peaksY.size() / 2u;
            size_t halfT = troughsY.size() / 2u;
            std::vector<double> pA(peaksY.begin(), peaksY.begin() + static_cast<ptrdiff_t>(halfP - 1));
            std::vector<double> pB(peaksY.begin() + static_cast<ptrdiff_t>(halfP + 1), peaksY.end());
            std::vector<double> tA(troughsY.begin(), troughsY.begin() + static_cast<ptrdiff_t>(halfT - 1));
            std::vector<double> tB(troughsY.begin() + static_cast<ptrdiff_t>(halfT + 1), troughsY.end());
            auto [sPA, wPA] = evalSeries(pA);
            auto [sPB, wPB] = evalSeries(pB);
            auto [sTA, wTA] = evalSeries(tA);
            auto [sTB, wTB] = evalSeries(tB);

            m.hasWaveGeometry  = true;
            m.waveWobbleBlocks = std::max({wPA, wPB, wTA, wTB});
            if (isSymmetricPreset) {
                m.hasDriftBlocks  = true;
                m.driftRefClicks  = std::min(200, m.trimmedClicks);
                double slopePerCyc = 0.25 * (sPA + sPB + sTA + sTB);
                m.waveDriftBlocks = (slopePerCyc * (static_cast<double>(m.driftRefClicks) / 2.0)) / 30.0;
            }
        } else {
            auto [slopeP, wobP] = evalSeries(peaksY);
            auto [slopeT, wobT] = evalSeries(troughsY);

            m.hasWaveGeometry  = true;
            m.waveWobbleBlocks = std::max(wobP, wobT);
            if (isSymmetricPreset) {
                m.hasDriftBlocks  = true;
                m.driftRefClicks  = std::min(200, m.trimmedClicks);
                double slopePerCyc = 0.5 * (slopeP + slopeT);
                m.waveDriftBlocks = (slopePerCyc * (static_cast<double>(m.driftRefClicks) / 2.0)) / 30.0;
            }
        }
    }

    return m;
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
        case WaveDeliveryMode::Ideal:    return "Virtual Kernel (0 ms)";
        case WaveDeliveryMode::UIThread: return "UI Thread Pipeline (1 ms)";
    }
    return "Virtual Kernel (0 ms)";
}

const char* wavePlayerModeName(WavePlayerMode mode) {
    return (mode == WavePlayerMode::TwoPlayer) ? "2P (Dual Multitouch)" : "1P (Single)";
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
    int pm = static_cast<int>(mod->getSavedValue<int64_t>("wave-player-mode", 0));
    m_selPlayerMode = (pm == 1) ? WavePlayerMode::TwoPlayer : WavePlayerMode::OnePlayer;

    int p = static_cast<int>(mod->getSavedValue<int64_t>("wave-preset", 0));
    if (p < 0 || p > 3) p = 0;
    m_selPreset = static_cast<WavePreset>(p);

    int d = static_cast<int>(mod->getSavedValue<int64_t>("wave-delivery-mode", 1));
    m_selDelivery = (d == 0) ? WaveDeliveryMode::Ideal : WaveDeliveryMode::UIThread;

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

WavePlayerMode WaveRunner::playerMode() {
    ensurePrefsLoaded();
    return m_selPlayerMode;
}

void WaveRunner::setPlayerMode(WavePlayerMode mode) {
    ensurePrefsLoaded();
    m_selPlayerMode = mode;
    Mod::get()->setSavedValue<int64_t>("wave-player-mode", static_cast<int64_t>(mode));
}

const char* WaveRunner::activeTestLevelId() {
    ensurePrefsLoaded();
    return (m_selPlayerMode == WavePlayerMode::TwoPlayer) ? kWave2PLevelId : kWave1PLevelId;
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
    if (LiveRunner::get().isBusy()) LiveRunner::get().cancel();

    if (m_selDelivery == WaveDeliveryMode::UIThread &&
        !bmi::platform::TouchBridge::get().isReady()) {
        return false;
    }
    m_runPlayerMode = m_selPlayerMode;
    m_runPreset     = m_selPreset;
    m_runDelivery   = m_selDelivery;
    m_runUsesNanos  = (m_runDelivery != WaveDeliveryMode::UIThread) && supportsNanosecondInput();

    switch (m_runPreset) {
        case WavePreset::Standard:
            m_holdMs    = m_runUsesNanos ? bmi::limits::kWaveStdHoldMs : bmi::limits::kWaveUiStdHoldMs;
            m_releaseMs = m_runUsesNanos ? bmi::limits::kWaveStdRelMs  : bmi::limits::kWaveUiStdRelMs;
            m_cycles    = m_runUsesNanos ? bmi::limits::kWaveStdCycles : bmi::limits::kWaveUiStdCycles;
            break;
        case WavePreset::CoS240:
            m_holdMs    = m_runUsesNanos ? bmi::limits::kWaveCosHoldMs : bmi::limits::kWaveUiCosHoldMs;
            m_releaseMs = m_runUsesNanos ? bmi::limits::kWaveCosRelMs  : bmi::limits::kWaveUiCosRelMs;
            m_cycles    = m_runUsesNanos ? bmi::limits::kWaveCosCycles : bmi::limits::kWaveUiCosCycles;
            break;
        case WavePreset::Fast:
            m_holdMs    = m_runUsesNanos ? bmi::limits::kWaveFastHoldMs : bmi::limits::kWaveUiFastHoldMs;
            m_releaseMs = m_runUsesNanos ? bmi::limits::kWaveFastRelMs  : bmi::limits::kWaveUiFastRelMs;
            m_cycles    = m_runUsesNanos ? bmi::limits::kWaveFastCycles : bmi::limits::kWaveUiFastCycles;
            break;
        case WavePreset::Custom:
            m_holdMs    = bmi::limits::clampWaveDurationMs(m_customHoldMs, m_runUsesNanos);
            m_releaseMs = bmi::limits::clampWaveDurationMs(m_customRelMs, m_runUsesNanos);
            m_cycles    = bmi::limits::clampWaveCycles(m_customCycles);
            break;
    }

    m_simDelayP50Ms = 0.0;
    m_simDelayP95Ms = 0.0;

    m_schedule.clear();
    m_nextEdgeIdx   = 0;
    m_injectedEdges.store(0, std::memory_order_relaxed);
    m_isHeldP1      = false;
    m_isHeldP2      = false;
    m_finishWaitNs  = 0;
    m_lastResult    = {};
    m_state         = WaveRunState::Armed;

    log::info(
        "BMI WaveRunner: armed players='{}' preset='{}' hold={}ms rel={}ms cycles={} delivery='{}' res={}",
        wavePlayerModeName(m_runPlayerMode),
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
    m_trailP1.clear();
    m_trailP2.clear();
    m_frameSamples.clear();
    m_frameDts.clear();
    stopUiWorker();
    if (!isBusy()) return;
    if (m_runDelivery != WaveDeliveryMode::UIThread) {
        if (auto* pl = PlayLayer::get()) {
            int64_t nowNs = bmi::clock::nowMonotonicNs();
            if (m_isHeldP1) emitButton(pl, false, false, nowNs);
            if (m_isHeldP2) emitButton(pl, false, true, nowNs);
        }
    }
    m_isHeldP1 = false;
    m_isHeldP2 = false;
    bmi::physics::AndroidSimClock::get().setSyntheticInputActive(false);
    TraceCollector::get().cancelInternal();
    m_schedule.clear();
    m_state = WaveRunState::Idle;
    log::info("BMI WaveRunner: cancelled");
}

void WaveRunner::onTrailPoint(bool isPlayer2, float x, float y) {
    if (!m_capturingTrail.load(std::memory_order_relaxed)) return;
    auto& vec = isPlayer2 ? m_trailP2 : m_trailP1;
    if (vec.size() >= 100000u) return;
    vec.push_back(TrailPoint{ x, y, m_injectedEdges.load(std::memory_order_relaxed) });
}

void WaveRunner::beginInjection(PlayLayer* pl, int64_t frameNowNs) {
    m_startSync        = bmi::sync::FramePacer::get().snapshot();
    m_nextEdgeIdx      = 0;
    m_injectedEdges.store(0, std::memory_order_relaxed);
    m_isHeldP1         = false;
    m_isHeldP2         = false;
    m_finishWaitNs     = 0;
    m_prevFrameNs      = frameNowNs;
    m_speedOrTwChanged = false;
    m_sizeChanged      = false;
    m_notWaveMode      = false;
    m_notTwoPlayerWave = false;
    m_hasStartState    = false;

    m_trailP1.clear();
    m_trailP1.reserve(static_cast<size_t>(m_cycles) * 6u + 64u);
    m_trailP2.clear();
    if (m_runPlayerMode == WavePlayerMode::TwoPlayer) {
        m_trailP2.reserve(static_cast<size_t>(m_cycles) * 6u + 64u);
    }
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
        m_trailP1.push_back(TrailPoint{ p1->getPositionX(), p1->getPositionY(), 0 });
        m_frameSamples.push_back(FramePosSample{ frameNowNs, p1->getPositionX() });
    }
    if (m_runPlayerMode == WavePlayerMode::TwoPlayer) {
        auto* p2 = pl ? pl->m_player2 : nullptr;
        if (!pl || !pl->m_gameState.m_isDualMode || !p2 || !p2->m_isDart) {
            m_notTwoPlayerWave = true;
        } else {
            m_startSizeP2 = p2->m_vehicleSize;
            m_trailP2.push_back(TrailPoint{ p2->getPositionX(), p2->getPositionY(), 0 });
        }
    }

    const int64_t holdNs  = static_cast<int64_t>(std::llround(m_holdMs * 1'000'000.0));
    const int64_t relNs   = static_cast<int64_t>(std::llround(m_releaseMs * 1'000'000.0));
    const int64_t cycleNs = holdNs + relNs;
    const int64_t t0RawNs = frameNowNs + ((m_runDelivery == WaveDeliveryMode::UIThread) ? 16'000'000LL : 10'000'000LL);
    const int64_t t0Ns    = m_runUsesNanos ? t0RawNs : ((t0RawNs / 1'000'000LL) * 1'000'000LL);

    stopUiWorker();
    m_schedule.clear();
    m_schedule.reserve(static_cast<size_t>(m_cycles) * ((m_runPlayerMode == WavePlayerMode::TwoPlayer) ? 4u : 2u));

    auto quantize = [&](int64_t ns) -> int64_t {
        if (m_runUsesNanos) return ns;
        return (ns / 1'000'000LL) * 1'000'000LL;
    };

    const int halfCycles  = m_cycles / 2;
    const int64_t phaseNs = quantize(cycleNs / 2);

    for (int i = 0; i < m_cycles; ++i) {
        int64_t p1Down = quantize(t0Ns + static_cast<int64_t>(i) * cycleNs);
        int64_t p1Up   = quantize(p1Down + holdNs);
        m_schedule.push_back(ScheduledEdge{ p1Down, p1Down, true,  false });
        m_schedule.push_back(ScheduledEdge{ p1Up,   p1Up,   false, false });

        if (m_runPlayerMode == WavePlayerMode::TwoPlayer) {
            // First 50% cycles: synchronous dual clicks; Second 50%: phase-shifted multitouch
            int64_t shift  = (i >= halfCycles) ? phaseNs : 0LL;
            int64_t p2Down = quantize(p1Down + shift);
            int64_t p2Up   = quantize(p2Down + holdNs);
            m_schedule.push_back(ScheduledEdge{ p2Down, p2Down, true,  true });
            m_schedule.push_back(ScheduledEdge{ p2Up,   p2Up,   false, true });
        }
    }

    if (m_runPlayerMode == WavePlayerMode::TwoPlayer) {
        std::stable_sort(m_schedule.begin(), m_schedule.end(), [](const ScheduledEdge& a, const ScheduledEdge& b) {
            if (a.deliverNs != b.deliverNs) return a.deliverNs < b.deliverNs;
            if (a.eventNs != b.eventNs)     return a.eventNs < b.eventNs;
            return static_cast<int>(a.isPlayer2) < static_cast<int>(b.isPlayer2);
        });
    }

    bmi::physics::AndroidSimClock::get().setSyntheticInputActive(true);
    TraceCollector::get().startInternal();
    m_capturingTrail.store(true, std::memory_order_release);
    m_state = WaveRunState::Running;
    if (m_runDelivery == WaveDeliveryMode::UIThread) {
        startUiWorker();
        log::info("BMI WaveRunner: UI Thread injection started ({}, {} edges)", wavePlayerModeName(m_runPlayerMode), m_schedule.size());
    } else {
        log::info("BMI WaveRunner: Virtual Kernel injection started ({}, {} edges)", wavePlayerModeName(m_runPlayerMode), m_schedule.size());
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
    bmi::platform::JniScope threadJni;
    (void)bmi::clock::configureThreadTimerSlack();
    auto& bridge = bmi::platform::TouchBridge::get();

    // 1P: far-right mid-height; 2P: left half = P1 (0.22), right half = P2 (0.78)
    constexpr float kNormX1P = 0.90f;
    constexpr float kNormXP1 = 0.22f;
    constexpr float kNormXP2 = 0.78f;
    constexpr float kNormY   = 0.50f;
    const bool is2P          = (m_runPlayerMode == WavePlayerMode::TwoPlayer);

    bool    p1Down     = false;
    bool    p2Down     = false;
    int64_t downTimeMs = 0;

    auto sendMultiState = [&](bool isP2, bool push, int64_t evMs) {
        if (!is2P) {
            if (push) {
                downTimeMs = evMs;
                bridge.injectSyntheticTouch(0, kNormX1P, kNormY, downTimeMs, evMs);
                p1Down = true;
            } else {
                int64_t dtMs = (downTimeMs > 0) ? downTimeMs : evMs;
                bridge.injectSyntheticTouch(1, kNormX1P, kNormY, dtMs, evMs);
                p1Down = false;
            }
            return;
        }

        // Authentic Android MotionEvent multitouch state machine:
        // ACTION_DOWN (0) when 0 -> 1 pointer; ACTION_POINTER_DOWN (5 | idx<<8) when 1 -> 2;
        // ACTION_POINTER_UP (6 | idx<<8) when 2 -> 1; ACTION_UP (1) when 1 -> 0.
        int   ids[2] = {0, 1};
        float xs[2]  = {kNormXP1, kNormXP2};
        float ys[2]  = {kNormY, kNormY};

        if (push) {
            if (!isP2) {
                if (p1Down) return;
                if (!p2Down) {
                    downTimeMs = evMs;
                    p1Down = true;
                    int   aIds[1] = {0};
                    float aXs[1]  = {kNormXP1};
                    float aYs[1]  = {kNormY};
                    bridge.injectSyntheticMultiTouch(0, 1, aIds, aXs, aYs, downTimeMs, evMs);
                } else {
                    p1Down = true;
                    // Pointers active: [P1(id=0, idx=0), P2(id=1, idx=1)], new pointer index = 0
                    int action = 5 | (0 << 8); // ACTION_POINTER_DOWN idx 0
                    bridge.injectSyntheticMultiTouch(action, 2, ids, xs, ys, downTimeMs, evMs);
                }
            } else {
                if (p2Down) return;
                if (!p1Down) {
                    downTimeMs = evMs;
                    p2Down = true;
                    int   aIds[1] = {1};
                    float aXs[1]  = {kNormXP2};
                    float aYs[1]  = {kNormY};
                    bridge.injectSyntheticMultiTouch(0, 1, aIds, aXs, aYs, downTimeMs, evMs);
                } else {
                    p2Down = true;
                    // Pointers active: [P1(id=0, idx=0), P2(id=1, idx=1)], new pointer index = 1
                    int action = 5 | (1 << 8); // ACTION_POINTER_DOWN idx 1
                    bridge.injectSyntheticMultiTouch(action, 2, ids, xs, ys, downTimeMs, evMs);
                }
            }
        } else {
            int64_t dtMs = (downTimeMs > 0) ? downTimeMs : evMs;
            if (!isP2) {
                if (!p1Down) return;
                if (p2Down) {
                    // Both currently down; P1 (index 0) is lifting
                    int action = 6 | (0 << 8); // ACTION_POINTER_UP idx 0
                    bridge.injectSyntheticMultiTouch(action, 2, ids, xs, ys, dtMs, evMs);
                    p1Down = false;
                } else {
                    int   aIds[1] = {0};
                    float aXs[1]  = {kNormXP1};
                    float aYs[1]  = {kNormY};
                    bridge.injectSyntheticMultiTouch(1, 1, aIds, aXs, aYs, dtMs, evMs);
                    p1Down = false;
                }
            } else {
                if (!p2Down) return;
                if (p1Down) {
                    // Both currently down; P2 (index 1) is lifting
                    int action = 6 | (1 << 8); // ACTION_POINTER_UP idx 1
                    bridge.injectSyntheticMultiTouch(action, 2, ids, xs, ys, dtMs, evMs);
                    p2Down = false;
                } else {
                    int   aIds[1] = {1};
                    float aXs[1]  = {kNormXP2};
                    float aYs[1]  = {kNormY};
                    bridge.injectSyntheticMultiTouch(1, 1, aIds, aXs, aYs, dtMs, evMs);
                    p2Down = false;
                }
            }
        }
    };

    for (size_t i = 0; i < m_schedule.size(); ++i) {
        if (m_uiWorkerStop.load(std::memory_order_acquire)) break;
        const auto& edge = m_schedule[i];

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
        sendMultiState(edge.isPlayer2, edge.push, evMs);
        m_injectedEdges.fetch_add(1, std::memory_order_relaxed);
    }

    int64_t nowMs = bmi::clock::nowMonotonicNs() / 1'000'000LL;
    if (p2Down) sendMultiState(true, false, nowMs);
    if (p1Down) sendMultiState(false, false, nowMs);
    m_uiWorkerDone.store(true, std::memory_order_release);
}

void WaveRunner::emitButton(PlayLayer* pl, bool push, bool isPlayer2, int64_t eventNs) {
    if (!pl) return;
    double tsVal  = (static_cast<double>(eventNs) / 1e9) * getAndroidTimestampFactor();
    size_t before = pl->m_queuedButtons.size();
    pl->queueButton(static_cast<int>(PlayerButton::Jump), push, isPlayer2, tsVal);
    if (pl->m_queuedButtons.size() > before) {
        pl->m_queuedButtons.back().m_timestamp = tsVal;
    }
}

void WaveRunner::onFrameStart(PlayLayer* pl, int64_t frameNowNs) {
    LiveRunner::get().onFrameStart(pl, frameNowNs);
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
        if (m_runPlayerMode == WavePlayerMode::TwoPlayer) {
            auto* p2 = pl->m_player2;
            if (!pl->m_gameState.m_isDualMode || !p2 || !p2->m_isDart) {
                m_notTwoPlayerWave = true;
            } else if (m_hasStartState && m_startSizeP2 > 0.f && std::abs(p2->m_vehicleSize - m_startSizeP2) > 1e-3f) {
                m_sizeChanged = true;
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
                emitButton(pl, edge.push, edge.isPlayer2, edge.eventNs);
                if (edge.isPlayer2) m_isHeldP2 = edge.push;
                else                m_isHeldP1 = edge.push;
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
    if (pl && m_runDelivery != WaveDeliveryMode::UIThread) {
        if (m_isHeldP1) emitButton(pl, false, false, frameNowNs);
        if (m_isHeldP2) emitButton(pl, false, true, frameNowNs);
    }
    m_isHeldP1 = false;
    m_isHeldP2 = false;
    m_schedule.clear();

    bmi::physics::AndroidSimClock::get().setSyntheticInputActive(false);

    std::vector<TraceEvent> events;
    std::vector<TraceFrame> frames;
    TraceCollector::get().stopInternal(events, frames);

    auto endSync = bmi::sync::FramePacer::get().snapshot();
    auto& cfg    = bmi::core::Config::get();

    WaveTestResult res{};
    res.playerMode         = m_runPlayerMode;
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
    res.notTwoPlayerWave   = m_notTwoPlayerWave;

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

        size_t lowCnt = std::max<size_t>(1, static_cast<size_t>(std::llround(static_cast<double>(dts.size()) * 0.01)));
        double lowSum = 0.0;
        for (size_t k = dts.size() - lowCnt; k < dts.size(); ++k) lowSum += dts[k];
        double lowAvgDt = lowSum / static_cast<double>(lowCnt);
        res.low1Fps = (lowAvgDt > 0.0) ? (1000.0 / lowAvgDt) : 0.0;
    }

    // --- Analyze P1 (and P2 in 2P mode) wave trails ---
    if (!res.notWaveMode && !res.speedOrTwChanged && m_frameSamples.size() >= 4) {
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
            std::vector<SimpleTrailPt> sP1;
            sP1.reserve(m_trailP1.size());
            for (auto const& p : m_trailP1) sP1.push_back(SimpleTrailPt{p.x, p.y, p.injectedEdges});
            res.p1 = analyzeWaveTrail(
                sP1, vxUnitsPerMs, m_holdMs, m_releaseMs,
                res.isSymmetricPreset, res.sizeChanged, m_cycles, -1
            );

            if (res.playerMode == WavePlayerMode::TwoPlayer && !res.notTwoPlayerWave) {
                std::vector<SimpleTrailPt> sP2;
                sP2.reserve(m_trailP2.size());
                for (auto const& p : m_trailP2) sP2.push_back(SimpleTrailPt{p.x, p.y, p.injectedEdges});
                // P2 shifts phase at cycle (m_cycles / 2) -> leg index ~(m_cycles - 1)
                int p2TransLeg = (m_cycles / 2) * 2 - 1;
                res.p2 = analyzeWaveTrail(
                    sP2, vxUnitsPerMs, m_holdMs, m_releaseMs,
                    res.isSymmetricPreset, res.sizeChanged, m_cycles, p2TransLeg
                );
            }

            // Mirror P1 (or combined worst metrics in 2P) into top-level fields
            const bool twoP = (res.playerMode == WavePlayerMode::TwoPlayer && res.p2.hasClickTiming);
            res.hasClickTiming   = res.p1.hasClickTiming && (res.playerMode == WavePlayerMode::OnePlayer || res.p2.hasClickTiming);
            res.trimmedClicks    = res.p1.trimmedClicks + (twoP ? res.p2.trimmedClicks : 0);
            res.holdLegsCount    = res.p1.holdLegsCount + (twoP ? res.p2.holdLegsCount : 0);
            res.releaseLegsCount = res.p1.releaseLegsCount + (twoP ? res.p2.releaseLegsCount : 0);
            res.clickErrP50Ms    = twoP ? std::max(res.p1.clickErrP50Ms, res.p2.clickErrP50Ms) : res.p1.clickErrP50Ms;
            res.clickErrP95Ms    = twoP ? std::max(res.p1.clickErrP95Ms, res.p2.clickErrP95Ms) : res.p1.clickErrP95Ms;
            res.clickErrMaxMs    = twoP ? std::max(res.p1.clickErrMaxMs, res.p2.clickErrMaxMs) : res.p1.clickErrMaxMs;
            res.holdAvgMs        = res.p1.holdAvgMs;
            res.holdErrP95Ms     = twoP ? std::max(res.p1.holdErrP95Ms, res.p2.holdErrP95Ms) : res.p1.holdErrP95Ms;
            res.releaseAvgMs     = res.p1.releaseAvgMs;
            res.releaseErrP95Ms  = twoP ? std::max(res.p1.releaseErrP95Ms, res.p2.releaseErrP95Ms) : res.p1.releaseErrP95Ms;
            res.biasMs           = (twoP && std::abs(res.p2.biasMs) > std::abs(res.p1.biasMs)) ? res.p2.biasMs : res.p1.biasMs;

            res.hasWaveGeometry  = res.p1.hasWaveGeometry && (res.playerMode == WavePlayerMode::OnePlayer || res.p2.hasWaveGeometry);
            res.waveWobbleBlocks = twoP ? std::max(res.p1.waveWobbleBlocks, res.p2.waveWobbleBlocks) : res.p1.waveWobbleBlocks;
            res.hasDriftBlocks   = res.p1.hasDriftBlocks && (res.playerMode == WavePlayerMode::OnePlayer || res.p2.hasDriftBlocks);
            res.driftRefClicks   = res.p1.driftRefClicks;
            res.waveDriftBlocks  = (twoP && std::abs(res.p2.waveDriftBlocks) > std::abs(res.p1.waveDriftBlocks))
                                     ? res.p2.waveDriftBlocks : res.p1.waveDriftBlocks;
            res.touchedBoundary  = res.p1.touchedBoundary || (twoP && res.p2.touchedBoundary);
        }
    }

    m_trailP1.clear();
    m_trailP2.clear();
    m_frameSamples.clear();
    m_frameDts.clear();

    res.valid = (res.injectedEdges >= 4);

    // --- Strict Dual-Axis Evaluation (never flatters CBF OFF or Click on Steps) ---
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

    if (abortedByPause) {
        res.inputVerdict = ProbeVerdict::Yellow;
        res.inputReason  = "Test stopped early (paused or exited level)";
    } else if (abortedByDeath) {
        res.inputVerdict = ProbeVerdict::Yellow;
        res.inputReason  = "Player died before test finished";
    } else if (res.notWaveMode) {
        res.inputVerdict = ProbeVerdict::Yellow;
        res.inputReason  = "Not in Wave mode";
    } else if (res.playerMode == WavePlayerMode::TwoPlayer && res.notTwoPlayerWave) {
        res.inputVerdict = ProbeVerdict::Yellow;
        res.inputReason  = "Level is not in 2-Player Dual Wave mode";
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
        res.inputReason  = "Test clicks were not processed by the level";
    } else if (!res.hasClickTiming || res.trimmedClicks < 4) {
        res.inputVerdict = ProbeVerdict::Red;
        res.inputReason  = (res.playerMode == WavePlayerMode::TwoPlayer)
            ? "Not enough clean clicks captured for both players"
            : "Not enough clean wave clicks captured";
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
            res.inputReason  = "Exact clicks with zero loss";
        } else if (inputGood) {
            res.inputVerdict = ProbeVerdict::Green;
            res.inputReason  = "Clean click timing";
        } else {
            res.inputVerdict = inputWarn ? ProbeVerdict::Yellow : ProbeVerdict::Red;
            std::vector<std::string> reasons;
            if (res.cbfWasActive && !clockGood && res.clampedEvents > 0) {
                reasons.push_back(fmt::format("clipped {:.1f}%", res.clampedPct));
            }
            if (res.cbfWasActive && res.resyncCount > 0) {
                reasons.push_back(fmt::format("resyncs {}", res.resyncCount));
            }
            if (phaseP95 > 0.35) {
                reasons.push_back(fmt::format("error {:.2f} ms", phaseP95));
            } else if (res.clickErrMaxMs > 1.00) {
                reasons.push_back(fmt::format("max spike {:.2f} ms", res.clickErrMaxMs));
            }
            if (absBias > 0.25) {
                reasons.push_back(fmt::format("bias {:+.2f} ms", res.biasMs));
            }
            if (res.hasWaveGeometry && wobble > 0.10) {
                reasons.push_back(fmt::format("wobble {:.2f} bl", wobble));
            }
            if (res.hasDriftBlocks && absDrift > 0.15) {
                reasons.push_back(fmt::format("drift {:+.2f} bl", res.waveDriftBlocks));
            }
            res.inputReason = reasons.empty() ? std::string("Click timing spread") : joinReasons(reasons);
        }
    }

    // 2. Frames Status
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
            res.framesReason  = "Flawless frame pacing";
        } else if (framesGood) {
            res.framesVerdict = ProbeVerdict::Green;
            res.framesReason  = "Stable frame pacing";
        } else {
            res.framesVerdict = framesWarn ? ProbeVerdict::Yellow : ProbeVerdict::Red;
            std::vector<std::string> reasons;
            if (res.targetFpsRef > 0 && res.fpsRatioPct < 97.0) {
                reasons.push_back(fmt::format("avg {:.1f}/{} FPS", res.avgFps, res.targetFpsRef));
            }
            if (res.overrunPct > 1.0) {
                reasons.push_back(fmt::format("slow frames {:.1f}%", res.overrunPct));
            }
            if (res.latchMissPct > 1.0) {
                reasons.push_back(fmt::format("VSync misses {:.1f}%", res.latchMissPct));
            }
            res.framesReason = reasons.empty() ? std::string("Frame pacing variance") : joinReasons(reasons);
        }
    }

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

    std::string driftLog = res.hasDriftBlocks
        ? fmt::format("{:+.3f} blocks (per {} clicks)", res.waveDriftBlocks, res.driftRefClicks)
        : (res.isSymmetricPreset ? std::string("N/A") : std::string("N/A (asymmetric)"));

    log::info(
        "\n=== BMI Diagnostic Test Result: {} ({}) ===\n"
        "  Input Status    : {} ({})\n"
        "  Frames Status   : {} ({})\n"
        "  Preset/Mode     : {} [hold={}ms, rel={}ms, cycles={}] | {} ({})\n"
        "  Edges           : inj={} | exec={} | clamped={} ({:.2f}%)\n"
        "  P1 Click Error  : {} (n={}: p50={:.2f}ms p95={:.2f}ms max={:.2f}ms | bias={:+.2f}ms | wobble={:.3f}bl | drift={:+.3f}bl)\n"
        "  P2 Click Error  : {} (n={}: p50={:.2f}ms p95={:.2f}ms max={:.2f}ms | bias={:+.2f}ms | wobble={:.3f}bl | drift={:+.3f}bl)\n"
        "  Combined Geom   : wobble={:.3f} blocks | drift={}\n"
        "  Frame & Clock   : avg={:.2f} / min={:.1f} / 1%low={:.1f} (tgt {} FPS, {:.1f}%, dt95={:.2f}ms, max={:.2f}ms, n={}) | max|phaseErr|={:.2f}ms | resyncs={}\n"
        "  Sync Deltas     : LatchMiss={} ({:.2f}%) | Overruns={} ({:.2f}%) | Drains={}",
        (res.deliveryMode == WaveDeliveryMode::UIThread) ? "UI Thread Pipeline Wave" : "Virtual Kernel Wave",
        wavePlayerModeName(res.playerMode),
        shortVerdict(res.inputVerdict), res.inputReason,
        shortVerdict(res.framesVerdict), res.framesReason,
        wavePresetName(res.preset),
        formatWaveDurationMs(res.holdMs, res.usesNanos),
        formatWaveDurationMs(res.releaseMs, res.usesNanos),
        res.plannedCycles,
        waveDeliveryModeName(res.deliveryMode),
        res.usesNanos ? "ns" : "1ms",
        res.injectedEdges, res.executedEvents, res.clampedEvents, res.clampedPct,
        res.p1.hasClickTiming ? "OK" : "N/A", res.p1.trimmedClicks,
        res.p1.clickErrP50Ms, res.p1.clickErrP95Ms, res.p1.clickErrMaxMs,
        res.p1.biasMs, res.p1.waveWobbleBlocks, res.p1.waveDriftBlocks,
        res.p2.hasClickTiming ? "OK" : "N/A", res.p2.trimmedClicks,
        res.p2.clickErrP50Ms, res.p2.clickErrP95Ms, res.p2.clickErrMaxMs,
        res.p2.biasMs, res.p2.waveWobbleBlocks, res.p2.waveDriftBlocks,
        res.waveWobbleBlocks, driftLog,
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
        const bool capWave = bmi::bench::WaveRunner::get().isCapturingTrail();
        const bool capLive = bmi::bench::LiveRunner::get().isCapturingTrail();
        if (capWave || capLive) {
            if (auto* pl = PlayLayer::get()) {
                if (pl->m_player1 && this == pl->m_player1->m_waveTrail) {
                    if (capWave) bmi::bench::WaveRunner::get().onTrailPoint(false, point.x, point.y);
                    if (capLive) bmi::bench::LiveRunner::get().onTrailPoint(point.x, point.y);
                } else if (capWave && pl->m_player2 && this == pl->m_player2->m_waveTrail) {
                    bmi::bench::WaveRunner::get().onTrailPoint(true, point.x, point.y);
                }
            }
        }
    }
};
