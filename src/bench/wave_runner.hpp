#pragma once
#include "sensor_probe.hpp"
#include "../sync/frame_pacer.hpp"
#include <Geode/binding/PlayLayer.hpp>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <string>
#include <vector>

namespace bmi::bench {

enum class WavePlayerMode : uint8_t {
    OnePlayer = 0, // Standard 1-Player wave level (ID: 154686609)
    TwoPlayer      // Dual 2-Player wave level (50% sync + 50% phase-shifted multitouch, ID: 00000000)
};

enum class WavePreset : uint8_t {
    Standard = 0, // 37.3 ms / 37.3 ms (37/37 in 1ms mode)
    CoS240,       // 12.5 ms / 12.5 ms (25/25 in 1ms mode)
    Fast,         //  7.3 ms /  7.3 ms (7/7 in 1ms mode)
    Custom        // User-defined Hold / Release / Cycles
};

enum class WaveDeliveryMode : uint8_t {
    Ideal = 0,     // 0 ms Virtual Kernel injection (pure engine / SimClock precision benchmark)
    UIThread       // Real Android UI Thread -> BmiTouchBridge -> GLSurfaceView -> GLThread pipeline (1 ms API)
};

enum class WaveRunState : uint8_t {
    Idle = 0,
    Armed,         // Waiting for active unpaused PlayLayer
    Warmup,        // Letting SimClock & FramePacer settle (0.5s)
    Running,       // Injecting clicks & capturing wave trail(s)
    Finished
};

struct WaveTrackMetrics {
    bool   hasClickTiming   = false;
    int    trimmedClicks    = 0;
    int    holdLegsCount    = 0;
    int    releaseLegsCount = 0;
    double clickErrP50Ms    = 0.0;
    double clickErrP95Ms    = 0.0;
    double clickErrMaxMs    = 0.0;
    double holdAvgMs        = 0.0;
    double holdErrP95Ms     = 0.0;
    double releaseAvgMs     = 0.0;
    double releaseErrP95Ms  = 0.0;
    double biasMs           = 0.0;

    bool   hasWaveGeometry  = false;
    double waveWobbleBlocks = 0.0;
    bool   hasDriftBlocks   = false;
    double waveDriftBlocks  = 0.0;
    int    driftRefClicks   = 0;
    bool   touchedBoundary  = false;
};

struct WaveTestResult {
    bool             valid          = false;
    WavePlayerMode   playerMode     = WavePlayerMode::OnePlayer;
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

    // Primary track metrics (P1; in 2P mode, p1 & p2 are stored explicitly as well)
    bool             hasClickTiming     = false;
    int              trimmedClicks      = 0;
    int              holdLegsCount      = 0;
    int              releaseLegsCount   = 0;
    double           clickErrP50Ms      = 0.0;
    double           clickErrP95Ms      = 0.0;
    double           clickErrMaxMs      = 0.0;
    double           holdAvgMs          = 0.0;
    double           holdErrP95Ms       = 0.0;
    double           releaseAvgMs       = 0.0;
    double           releaseErrP95Ms    = 0.0;
    double           biasMs             = 0.0;

    bool             hasWaveGeometry    = false;
    double           waveWobbleBlocks   = 0.0;
    bool             isSymmetricPreset  = true;
    bool             hasDriftBlocks     = false;
    double           waveDriftBlocks    = 0.0;
    int              driftRefClicks     = 0;

    WaveTrackMetrics p1{};
    WaveTrackMetrics p2{};
    bool             notTwoPlayerWave   = false;

    // Track integrity flags
    bool             speedOrTwChanged   = false;
    bool             sizeChanged        = false;
    bool             touchedBoundary    = false;
    bool             notWaveMode        = false;
    bool             clickOnStepsActive = false;

    // Frame & SimClock stability
    int              frameCount     = 0;
    double           avgFps         = 0.0;
    double           minFps         = 0.0;
    double           low1Fps        = 0.0;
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

    int              targetFpsRef   = 0;
    double           fpsRatioPct    = 0.0;
    double           overrunPct     = 0.0;
    double           latchMissPct   = 0.0;

    bool             abortedByDeath = false;
    bool             abortedByPause = false;
    bool             cbfModEnabled  = false;
    bool             cbfWasActive   = false;
    ProbeVerdict     inputVerdict   = ProbeVerdict::None;
    std::string      inputReason;
    ProbeVerdict     framesVerdict  = ProbeVerdict::None;
    std::string      framesReason;
    ProbeVerdict     verdict        = ProbeVerdict::None;
    std::string      summary;
};

class WaveRunner {
public:
    static WaveRunner& get();

    WavePlayerMode   playerMode();
    void             setPlayerMode(WavePlayerMode mode);
    const char*      activeTestLevelId();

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

    bool             supportsNanosecondInput() const;

    bool             armCurrent();
    void             cancel();

    void             onFrameStart(PlayLayer* pl, int64_t frameNowNs);

    bool             isCapturingTrail() const { return m_capturingTrail.load(std::memory_order_relaxed); }
    void             onTrailPoint(bool isPlayer2, float x, float y);

    WaveRunState     state() const { return m_state; }
    bool             isBusy() const {
        return m_state == WaveRunState::Armed ||
               m_state == WaveRunState::Warmup ||
               m_state == WaveRunState::Running;
    }
    int              injectedSoFar() const { return m_injectedEdges.load(std::memory_order_relaxed); }
    int              plannedEdges() const {
        return m_cycles * ((m_runPlayerMode == WavePlayerMode::TwoPlayer) ? 4 : 2);
    }

    const WaveTestResult& lastResult() const { return m_lastResult; }
    bool                  hasResult() const { return m_lastResult.valid; }

private:
    WaveRunner() = default;
    ~WaveRunner() { stopUiWorker(); }

    struct ScheduledEdge {
        int64_t eventNs   = 0;
        int64_t deliverNs = 0;
        bool    push      = false;
        bool    isPlayer2 = false;
    };

    struct TrailPoint {
        float x             = 0.f;
        float y             = 0.f;
        int   injectedEdges = 0;
    };

    struct FramePosSample {
        int64_t tNs = 0;
        float   x   = 0.f;
    };

    void ensurePrefsLoaded();
    void beginInjection(PlayLayer* pl, int64_t frameNowNs);
    void emitButton(PlayLayer* pl, bool push, bool isPlayer2, int64_t eventNs);
    void finalize(PlayLayer* pl, bool abortedByDeath, bool abortedByPause, int64_t frameNowNs);
    void startUiWorker();
    void stopUiWorker();
    void uiWorkerLoop();

    bool             m_prefsLoaded   = false;
    WavePlayerMode   m_selPlayerMode = WavePlayerMode::OnePlayer;
    WavePreset       m_selPreset     = WavePreset::Standard;
    WaveDeliveryMode m_selDelivery   = WaveDeliveryMode::UIThread;
    double           m_customHoldMs  = 37.3;
    double           m_customRelMs   = 37.3;
    int              m_customCycles  = 60;

    WaveRunState     m_state         = WaveRunState::Idle;
    WavePlayerMode   m_runPlayerMode = WavePlayerMode::OnePlayer;
    WavePreset       m_runPreset     = WavePreset::Standard;
    WaveDeliveryMode m_runDelivery   = WaveDeliveryMode::UIThread;
    bool             m_runUsesNanos  = true;
    double           m_simDelayP50Ms = 0.0;
    double           m_simDelayP95Ms = 0.0;
    double           m_holdMs        = 37.3;
    double           m_releaseMs     = 37.3;
    int              m_cycles        = 60;

    int64_t          m_warmupEndNs   = 0;
    int64_t          m_finishWaitNs  = 0;
    size_t           m_nextEdgeIdx   = 0;
    std::atomic<int> m_injectedEdges{0};
    bool             m_isHeldP1      = false;
    bool             m_isHeldP2      = false;

    std::atomic<bool>           m_capturingTrail{false};
    int64_t                     m_prevFrameNs      = 0;
    float                       m_startSpeed       = 0.f;
    float                       m_startSize        = 0.f;
    float                       m_startSizeP2      = 0.f;
    float                       m_startTimewarp    = 1.f;
    bool                        m_hasStartState    = false;
    bool                        m_speedOrTwChanged = false;
    bool                        m_sizeChanged      = false;
    bool                        m_notWaveMode      = false;
    bool                        m_notTwoPlayerWave = false;

    std::vector<TrailPoint>     m_trailP1;
    std::vector<TrailPoint>     m_trailP2;
    std::vector<FramePosSample> m_frameSamples;
    std::vector<double>         m_frameDts;

    std::vector<ScheduledEdge> m_schedule;
    std::thread                m_uiWorker;
    std::mutex                 m_uiWorkerMutex;
    std::condition_variable    m_uiWorkerCv;
    std::atomic<bool>          m_uiWorkerStop{false};
    std::atomic<bool>          m_uiWorkerDone{false};
    bmi::sync::SyncSnapshot    m_startSync{};
    WaveTestResult             m_lastResult{};
};

std::string formatWaveDurationMs(double ms, bool allowNanos);
const char* wavePresetName(WavePreset preset);
const char* waveDeliveryModeName(WaveDeliveryMode mode);
const char* wavePlayerModeName(WavePlayerMode mode);

} // namespace bmi::bench
