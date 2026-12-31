#pragma once
#include "sensor_probe.hpp"
#include "../sync/frame_pacer.hpp"
#include <Geode/binding/PlayLayer.hpp>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace bmi::bench {

enum class LiveRunState : uint8_t {
    Idle = 0,
    Armed,   // Waiting for active unpaused PlayLayer
    Running, // Capturing real gameplay until pause or level exit
    Finished
};

enum class LiveTimestampKind : uint8_t {
    None = 0,      // No button events observed
    Nanoseconds,   // Real sub-ms kernel timestamps (Android 14+ touch / supported input)
    Milliseconds,  // 1 ms quantized timestamps (Android < 14 or 1 ms input path)
    MissingZero    // Events arrived with timestamp == 0 (e.g. external keyboard/gamepad without ts)
};

struct LiveTestResult {
    bool               valid               = false;
    double             activeDurationSec   = 0.0;
    int                attemptsCount       = 1;

    // Frame pacing & VSync calibration
    int                frameCount          = 0;
    double             avgFps              = 0.0;
    double             minFps              = 0.0;
    double             low1Fps             = 0.0;
    double             dtP95Ms             = 0.0;
    double             dtMaxMs             = 0.0;
    int                hwHz                = 0;
    int                targetFpsRef        = 0;
    double             fpsRatioPct         = 0.0;
    int                latchMissDelta      = 0;
    int                overrunDelta        = 0;
    int                drainDelta          = 0;
    double             overrunPct          = 0.0;
    double             latchMissPct        = 0.0;
    double             a2pMs               = 0.0;
    double             l2pMs               = 0.0;

    // Anchor work distribution & VSync Safety Margin suggestion
    bool               anchorWasLocked     = false;
    bool               syncDriftSeen       = false;
    int                workSampleCount     = 0;
    double             workP50Ms           = 0.0;
    double             workP95Ms           = 0.0;
    double             workP99Ms           = 0.0;
    bool               hasMarginRec        = false;
    double             recommendedMarginMs = 2.0;

    // Real human input path (touch + keyboard / SayoDevice / triggers)
    int                buttonEvents        = 0;
    int                zeroTsEvents        = 0;
    int                subMsTsEvents       = 0;
    LiveTimestampKind  timestampKind       = LiveTimestampKind::None;

    // Hardware Kernel -> UI (from BmiTouchBridge DOWN/UP events)
    int                hwTouchEvents       = 0;
    double             kernelToUiP50Ms     = 0.0;
    double             kernelToUiP95Ms     = 0.0;
    double             kernelToUiMaxMs     = 0.0;

    // Kernel -> GLThread / Physics exec & SimClock health
    double             kernelToGlP50Ms     = 0.0;
    double             kernelToGlP95Ms     = 0.0;
    double             evToExecP50Ms       = 0.0;
    double             evToExecP95Ms       = 0.0;
    double             estTotalP50Ms       = 0.0; // Kernel -> Exec + display present
    int                executedEvents      = 0;
    int                clampedEvents       = 0;
    double             clampedPct          = 0.0;
    int                resyncCount         = 0;
    double             phaseErrMaxMs       = 0.0;
    bool               cbfModEnabled       = false;
    bool               cbfWasActive        = false;

    // Real human wave click accuracy (HardStreak leg dx/vx vs kernel t_ev delta)
    bool               hasLiveWaveError    = false;
    int                liveWaveClicks      = 0;
    double             liveClickErrP50Ms   = 0.0;
    double             liveClickErrP95Ms   = 0.0;
    double             liveClickErrMaxMs   = 0.0;

    // Dual-axis verdict (strict and objective regardless of CBF/CoS mode)
    ProbeVerdict       inputVerdict        = ProbeVerdict::None;
    std::string        inputReason;
    ProbeVerdict       framesVerdict       = ProbeVerdict::None;
    std::string        framesReason;
    ProbeVerdict       verdict             = ProbeVerdict::None;
};

class LiveRunner {
public:
    static LiveRunner& get();

    bool               armCurrent();
    void               cancel();

    void               onFrameStart(PlayLayer* pl, int64_t frameNowNs);
    void               onDrawSceneTick(int64_t nowNs);

    static bool        isRecordingWorkFast() { return s_recordingWork.load(std::memory_order_relaxed); }
    void               onAnchorWorkSample(double workMs);

    bool               isCapturingTrail() const { return m_capturingTrail.load(std::memory_order_relaxed); }
    void               onTrailPoint(float x, float y);

    LiveRunState       state() const { return m_state; }
    bool               isBusy() const { return m_state == LiveRunState::Armed || m_state == LiveRunState::Running; }
    bool               isPausedByDeath() const { return m_pausedByDeath; }
    double             elapsedSec() const { return static_cast<double>(m_activeElapsedNs) / 1e9; }
    int                capturedButtonsSoFar() const { return m_buttonEvents; }

    const LiveTestResult& lastResult() const { return m_lastResult; }
    bool                  hasResult() const { return m_lastResult.valid; }
    uint64_t              resultRevision() const { return m_resultRev; }

private:
    LiveRunner() = default;

    struct LiveEdge {
        int64_t eventNs = 0;
        bool    push    = false;
    };

    struct TrailPoint {
        float x       = 0.f;
        float y       = 0.f;
        int   edgeCnt = 0;
    };

    struct FramePosSample {
        int64_t tNs = 0;
        float   x   = 0.f;
    };

    void beginSession(PlayLayer* pl, int64_t nowNs);
    void pauseSyncSegment();
    void resumeSyncSegment();
    void flushWaveSegment();
    void finalize();

    static std::atomic<bool> s_recordingWork;

    LiveRunState       m_state             = LiveRunState::Idle;
    bool               m_pausedByDeath     = false;
    int64_t            m_frameGraceEndNs   = 0;     // Ignores GD's 1-3 frame init/respawn hitch
    bool               m_inFrameGrace      = false;
    int64_t            m_activeElapsedNs   = 0;
    int64_t            m_prevFrameNs       = 0;
    int                m_attemptsCount     = 1;

    int                m_buttonEvents      = 0;
    int                m_zeroTsEvents      = 0;
    int                m_subMsTsEvents     = 0;
    int64_t            m_lastSeenBtnEvNs   = -1;
    bool               m_lastSeenBtnPush   = false;
    bool               m_hadLastBtn        = false;

    std::atomic<bool>           m_capturingTrail{false};
    bool                        m_inWaveSeg     = false;
    float                       m_segSpeed      = 0.f;
    float                       m_segSize       = 0.f;
    float                       m_segTimewarp   = 1.f;
    std::vector<LiveEdge>       m_segEdges;
    std::vector<TrailPoint>     m_segTrail;
    std::vector<FramePosSample> m_segFrames;
    std::vector<double>         m_waveClickAbsErrMs;

    std::vector<double>         m_frameDts;
    std::vector<double>         m_workSamplesMs;
    std::vector<double>         m_kernelToGlMs;
    bool                        m_sawAnchorLock = false;

    // Active-only FramePacer delta accumulators (excludes level-start / death / respawn hitches)
    bool                        m_syncSegActive = false;
    bmi::sync::SyncSnapshot     m_segStartSync{};
    int                         m_accLatchMiss  = 0;
    int                         m_accOverruns   = 0;
    int                         m_accDrains     = 0;
    int                         m_highWaitStreak = 0;
    bool                        m_syncDriftSeen = false;

    LiveTestResult              m_lastResult{};
    uint64_t                    m_resultRev     = 0;
};

const char* liveTimestampKindName(LiveTimestampKind kind);

} // namespace bmi::bench
