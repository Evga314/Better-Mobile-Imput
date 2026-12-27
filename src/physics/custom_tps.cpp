#include "custom_tps.hpp"
#include "../core/config.hpp"
#include <Geode/Geode.hpp>
#include <Geode/binding/GameManager.hpp>
#include <algorithm>
#include <cmath>

namespace bmi::physics {

namespace {
constexpr double kVanillaTps   = 240.0;
constexpr double kMinDetectTps = 30.0;
constexpr double kMaxDetectTps = 2400.0;
constexpr double kMatchTolTps  = 1.5;
} // namespace

CustomTpsTracker& CustomTpsTracker::get() {
    static CustomTpsTracker inst;
    return inst;
}

void CustomTpsTracker::reset(bool resetDetected) {
    m_prevSteps     = 0;
    m_prevModDt     = 0.0;
    m_candStreak    = 0;
    m_trackingFrame = false;
    if (resetDetected) {
        m_detectedTps.store(kVanillaTps, std::memory_order_relaxed);
        m_candTps = kVanillaTps;
    }
}

void CustomTpsTracker::onFrame(PlayLayer* pl, double modifiedDelta, float timewarp, bool cbfDisabled) {
    auto& cfg = bmi::core::Config::get();
    if (cbfDisabled ||
        !cfg.cbfEnabled.load(std::memory_order_relaxed) ||
        !cfg.customTpsSupport.load(std::memory_order_relaxed)) {
        reset(true);
        return;
    }

    if (m_trackingFrame && m_prevSteps > 0 && m_prevModDt > 1e-6) {
        double t = (static_cast<double>(m_prevSteps) * static_cast<double>(std::min(1.0f, m_prevTw))) / m_prevModDt;
        if (t >= kMinDetectTps && t <= kMaxDetectTps) {
            double rounded = std::round(t);
            if (std::abs(t - rounded) < 0.25) t = rounded;

            if (std::abs(t - m_candTps) < kMatchTolTps) {
                double cur = m_detectedTps.load(std::memory_order_relaxed);
                if (++m_candStreak >= 3 && std::abs(t - cur) >= kMatchTolTps) {
                    double locked = (std::abs(t - kVanillaTps) < kMatchTolTps) ? kVanillaTps : t;
                    m_detectedTps.store(locked, std::memory_order_relaxed);
                    geode::log::info("BMI CustomTps: locked to {:.2f} TPS", locked);
                }
            } else {
                m_candTps    = t;
                m_candStreak = 1;
            }
        }
    }

    m_prevSteps = 0;
    bool valid = pl &&
                 !pl->m_playerDied &&
                 !pl->m_isPaused &&
                 !GameManager::sharedState()->getEditorLayer() &&
                 modifiedDelta > 0.0;
    m_trackingFrame = valid;
    m_prevModDt     = valid ? modifiedDelta : 0.0;
    m_prevTw        = timewarp;
}

void CustomTpsTracker::onProcessCommands() {
    if (!m_trackingFrame) return;
    auto& cfg = bmi::core::Config::get();
    if (cfg.cbfEnabled.load(std::memory_order_relaxed) &&
        cfg.customTpsSupport.load(std::memory_order_relaxed)) {
        m_prevSteps++;
    }
}

int CustomTpsTracker::calculateVanillaStepCount(double delta, float timewarp, bool forceVanilla) const {
    auto& cfg = bmi::core::Config::get();
    double tps = m_detectedTps.load(std::memory_order_relaxed);
    if (forceVanilla ||
        !cfg.cbfEnabled.load(std::memory_order_relaxed) ||
        !cfg.customTpsSupport.load(std::memory_order_relaxed) ||
        std::abs(tps - kVanillaTps) < kMatchTolTps) {
        return static_cast<int>(std::round(std::max(1.0, ((delta * 60.0) / std::min(1.0f, timewarp)) * 4.0)));
    }
    return static_cast<int>(std::round(std::max(1.0, (delta * tps) / std::min(1.0f, timewarp))));
}

} // namespace bmi::physics
