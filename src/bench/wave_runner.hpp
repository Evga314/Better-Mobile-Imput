#pragma once
#include "sensor_probe.hpp"
#include "../sync/frame_pacer.hpp"
#include <Geode/binding/PlayLayer.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace bmi::bench {

enum class WavePreset : uint8_t {
    Standard = 0, // 37.3 ms / 37.3 ms, 60 cycles
    CoS240,       // 12.5 ms / 12.5 ms, 100 cycles (exact 3/240s ticks for Click-on-Steps)
    Fast,         //  7.3 ms /  7.3 ms, 120 cycles (fast non-multiple stress test)
    Custom        // User-defined Hold / Release / Cycles (1 ns step on API 34+, 1 ms on API < 34)
};

enum class WaveDeliveryMode : uint8_t {
    Ideal = 0,     // 0 ms delivery delay (pure engine / SimClock precision benchmark)
    SensorProfile  // Simulates device Kernel -> Game delay from SensorProbe (stresses Input Window)
};

enum class WaveRunState : uint8_t {
    Idle = 0,
    Armed,         // Waiting for active unpaused PlayLayer
    Warmup,        // Letting SimClock & FramePacer settle (0.5s)
    Running,       // Virtual Kernel injecting nanosecond-accurate PlayerButtonCommand
    Finished
};

struct WaveTestResult {
    bool             valid          = false;
    WavePreset       preset         = WavePreset::Standard;
    WaveDeliveryMode deliveryMode   = WaveDeliveryMode::Ideal;
    bool             usesNanos      = true;
    double           simDelayP50Ms  = 0.0;
    double           simDelayP95Ms  = 0.0;
    double           holdMs         = 0.0;
    double           releaseMs      = 0.0;
    int              plannedCycles  = 0;
    int              injectedEdges  = 0;
    int              executedEvents = 0;
    int              clampedEvents  = 0;
    double           clampedPct     = 0.0;

    // Event timing (populated when CBF Precision Fix is active)
    double           evToExecP50Ms  = 0.0;
    double           evToExecP95Ms  = 0.0;
    double           evToExecMaxMs  = 0.0;
    double           rxToExecP95Ms  = 0.0;

    // Wave trajectory symmetry from PlayerObject::m_position (when >= 4 complete cycles)
    bool             hasWaveCoords  = false;
    double           netDyPerCycle  = 0.0;
    double           peakDriftY     = 0.0;

    // Frame & SimClock stability
    int              frameCount     = 0;
    double           avgFps         = 0.0;
    double           dtP95Ms        = 0.0;
    double           dtMaxMs        = 0.0;
    double           phaseErrMaxMs  = 0.0;
    int              resyncCount    = 0;

    // FramePacer deltas during run
    int              hwHz           = 0;
    int              latchMissDelta = 0;
    int              overrunDelta   = 0;
    int              drainDelta     = 0;
    double           a2pMs          = 0.0;
    double           l2pMs          = 0.0;
    double           waitMs         = 0.0;

    bool             abortedByDeath = false;
    bool             abortedByPause = false;
    bool             cbfWasActive   = false;
    ProbeVerdict     verdict        = ProbeVerdict::None;
    std::string      summary;
};

class WaveRunner {
public:
    static WaveRunner& get();

    // Persistent user selection (survives popup close and game restarts)
    WavePreset       selectedPreset();
    void             setSelectedPreset(WavePreset preset);

    WaveDeliveryMode deliveryMode();
    void             setDeliveryMode(WaveDeliveryMode mode);

    double           customHoldMs();
    double           customReleaseMs();
    int              customCycles();
    void             setCustomHoldMs(double ms);
    void             setCustomReleaseMs(double ms);
    void             setCustomCycles(int cycles);

    // True on Android 14+ (API 34+), where nanosecond touch timestamps are supported
    bool             supportsNanosecondInput() const;

    // Arm the test using currently saved preset / custom values & delivery mode
    bool             armCurrent();
    void             cancel();

    // Called on GLThread from cbf_adapter::onFrameStart right before GJBaseGameLayer::update
    void             onFrameStart(PlayLayer* pl, int64_t frameNowNs);

    WaveRunState     state() const { return m_state; }
    bool             isBusy() const {
        return m_state == WaveRunState::Armed ||
               m_state == WaveRunState::Warmup ||
               m_state == WaveRunState::Running;
    }
    int              injectedSoFar() const { return m_injectedEdges; }
    int              plannedEdges() const { return m_cycles * 2; }

    const WaveTestResult& lastResult() const { return m_lastResult; }
    bool                  hasResult() const { return m_lastResult.valid; }

private:
    WaveRunner() = default;

    struct ScheduledEdge {
        int64_t eventNs   = 0;
        int64_t deliverNs = 0;
        bool    push      = false;
    };

    void ensurePrefsLoaded();
    void beginInjection(int64_t frameNowNs);
    void emitButton(PlayLayer* pl, bool push, int64_t eventNs);
    void finalize(PlayLayer* pl, bool abortedByDeath, bool abortedByPause, int64_t frameNowNs);

    bool             m_prefsLoaded   = false;
    WavePreset       m_selPreset     = WavePreset::Standard;
    WaveDeliveryMode m_selDelivery   = WaveDeliveryMode::Ideal;
    double           m_customHoldMs  = 37.3;
    double           m_customRelMs   = 37.3;
    int              m_customCycles  = 60;

    WaveRunState     m_state         = WaveRunState::Idle;
    WavePreset       m_runPreset     = WavePreset::Standard;
    WaveDeliveryMode m_runDelivery   = WaveDeliveryMode::Ideal;
    bool             m_runUsesNanos  = true;
    double           m_simDelayP50Ms = 0.0;
    double           m_simDelayP95Ms = 0.0;
    double           m_holdMs        = 37.3;
    double           m_releaseMs     = 37.3;
    int              m_cycles        = 60;

    int64_t          m_warmupEndNs   = 0;
    int64_t          m_finishWaitNs  = 0;
    size_t           m_nextEdgeIdx   = 0;
    int              m_injectedEdges = 0;
    bool             m_isHeld        = false;

    std::vector<ScheduledEdge> m_schedule;
    bmi::sync::SyncSnapshot    m_startSync{};
    WaveTestResult             m_lastResult{};
};

std::string formatWaveDurationMs(double ms, bool allowNanos);
const char* wavePresetName(WavePreset preset);
const char* waveDeliveryModeName(WaveDeliveryMode mode);

} // namespace bmi::bench
