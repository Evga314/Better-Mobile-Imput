#pragma once
#include <Geode/binding/PlayLayer.hpp>
#include <atomic>

namespace bmi::physics {

class CustomTpsTracker {
public:
    static CustomTpsTracker& get();

    // Resets per-frame accumulators; if resetDetected=true, returns detected TPS to vanilla 240.0
    void reset(bool resetDetected = false);

    // Called once per PlayLayer frame inside GJBaseGameLayer::calculateSteps
    void onFrame(PlayLayer* pl, double modifiedDelta, float timewarp, bool cbfDisabled);

    // Called on each physics tick inside GJBaseGameLayer::processCommands
    void onProcessCommands();

    // Returns step count using effectiveTps() (manual override or auto-detected)
    int calculateVanillaStepCount(double delta, float timewarp, bool forceVanilla) const;

    double detectedTps() const { return m_detectedTps.load(std::memory_order_relaxed); }
    double effectiveTps() const;

    // Consumes a pending manual-vs-actual TPS mismatch warning (called on pause/exit)
    bool consumeMismatchWarning(double& outManual, double& outDetected);

private:
    CustomTpsTracker() = default;

    std::atomic<double> m_detectedTps{240.0};
    double m_prevModDt          = 0.0;
    double m_candTps            = 240.0;
    float  m_prevTw             = 1.0f;
    int    m_prevSteps          = 0;
    int    m_candStreak         = 0;
    bool   m_trackingFrame      = false;

    // Manual-vs-detected mismatch detector (zero cost on pause/exit, 0 UI calls in gameplay)
    int    m_mismatchStreak     = 0;
    bool   m_mismatchPending    = false;
    double m_mismatchManual     = 0.0;
    double m_mismatchDetected   = 240.0;
    double m_lastWarnedManual   = 0.0;
    double m_lastWarnedDetected = 0.0;
};

} // namespace bmi::physics
