#include "custom_tps.hpp"
#include "../core/config.hpp"
#include "../core/limits.hpp"
#include <Geode/Geode.hpp>
#include <Geode/binding/GameManager.hpp>
#include <algorithm>
#include <cmath>

namespace bmi::physics {

namespace {
constexpr double kVanillaTps       = 240.0;
constexpr double kMinDetectTps     = 30.0;
constexpr double kMaxDetectTps     = 10000.0;
constexpr double kMatchTolTps      = 0.005;
constexpr double kMismatchTolTps   = 0.5;
constexpr int    kMismatchStreak   = 8;
} // namespace

CustomTpsTracker& CustomTpsTracker::get() {
    static CustomTpsTracker inst;
    return inst;
}

void CustomTpsTracker::reset(bool resetDetected) {
    m_prevSteps      = 0;
    m_prevModDt      = 0.0;
    m_candStreak     = 0;
    m_trackingFrame  = false;
    m_mismatchStreak = 0;
    if (resetDetected) {
        m_detectedTps.store(kVanillaTps, std::memory_order_relaxed);
        m_candTps            = kVanillaTps;
        m_mismatchPending    = false;
        m_lastWarnedManual   = 0.0;
        m_lastWarnedDetected = 0.0;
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

    const bool twStable = (std::abs(timewarp - m_prevTw) <= 1e-4f);
    if (m_trackingFrame && twStable && m_prevSteps > 0 && m_prevModDt > 1e-6) {
        double t = (static_cast<double>(m_prevSteps) * static_cast<double>(std::min(1.0f, m_prevTw))) / m_prevModDt;
        if (t >= kMinDetectTps && t <= kMaxDetectTps) {
            // Round to 0.01 TPS (float32 noise <= 0.0008 TPS even at 10000 TPS)
            double rounded = std::round(t * 100.0) / 100.0;
            if (std::abs(t - rounded) < 0.005) t = rounded;

            if (std::abs(t - m_candTps) < kMatchTolTps) {
                double cur = m_detectedTps.load(std::memory_order_relaxed);
                if (++m_candStreak >= 2 && std::abs(t - cur) >= kMatchTolTps) {
                    double locked = (std::abs(t - kVanillaTps) < kMatchTolTps) ? kVanillaTps : t;
                    m_detectedTps.store(locked, std::memory_order_relaxed);
                    geode::log::info("BMI CustomTps: locked to {:.2f} TPS", locked);
                }
            } else {
                m_candTps    = t;
                m_candStreak = 1;
            }

            // If user entered a manual TPS, quietly check whether actual game TPS disagrees
            double manual = cfg.customTpsValue.load(std::memory_order_relaxed);
            if (manual >= bmi::limits::kCustomTpsMinNonZero) {
                double measured = m_detectedTps.load(std::memory_order_relaxed);
                if (m_candStreak >= 2 && std::abs(manual - measured) > kMismatchTolTps) {
                    if (++m_mismatchStreak >= kMismatchStreak) {
                        bool sameAsLast =
                            (std::abs(manual - m_lastWarnedManual) < 0.01) &&
                            (std::abs(measured - m_lastWarnedDetected) < 0.5);
                        if (!sameAsLast) {
                            m_mismatchPending  = true;
                            m_mismatchManual   = manual;
                            m_mismatchDetected = measured;
                        }
                    }
                } else {
                    m_mismatchStreak = 0;
                }
            } else {
                m_mismatchStreak     = 0;
                m_mismatchPending    = false;
                m_lastWarnedManual   = 0.0;
                m_lastWarnedDetected = 0.0;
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
    if (m_trackingFrame) m_prevSteps++;
}

int CustomTpsTracker::calculateVanillaStepCount(double delta, float timewarp, bool forceVanilla) const {
    auto& cfg = bmi::core::Config::get();
    double tps = effectiveTps();
    if (forceVanilla ||
        !cfg.cbfEnabled.load(std::memory_order_relaxed) ||
        !cfg.customTpsSupport.load(std::memory_order_relaxed) ||
        std::abs(tps - kVanillaTps) < kMatchTolTps) {
        return static_cast<int>(std::round(std::max(1.0, ((delta * 60.0) / std::min(1.0f, timewarp)) * 4.0)));
    }
    return static_cast<int>(std::round(std::max(1.0, (delta * tps) / std::min(1.0f, timewarp))));
}

double CustomTpsTracker::effectiveTps() const {
    auto& cfg = bmi::core::Config::get();
    if (!cfg.cbfEnabled.load(std::memory_order_relaxed) ||
        !cfg.customTpsSupport.load(std::memory_order_relaxed)) {
        return kVanillaTps;
    }
    double manual = cfg.customTpsValue.load(std::memory_order_relaxed);
    if (manual >= bmi::limits::kCustomTpsMinNonZero && manual <= bmi::limits::kCustomTpsMax) {
        return manual;
    }
    double tps = m_detectedTps.load(std::memory_order_relaxed);
    return (tps >= kMinDetectTps && tps <= kMaxDetectTps) ? tps : kVanillaTps;
}

bool CustomTpsTracker::consumeMismatchWarning(double& outManual, double& outDetected) {
    if (!m_mismatchPending) return false;
    m_mismatchPending    = false;
    m_lastWarnedManual   = m_mismatchManual;
    m_lastWarnedDetected = m_mismatchDetected;
    outManual            = m_mismatchManual;
    outDetected          = m_mismatchDetected;
    return true;
}

} // namespace bmi::physics
