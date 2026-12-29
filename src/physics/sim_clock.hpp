#pragma once
#include "cbf_upstream/includes.hpp"
#include <Geode/binding/GJBaseGameLayer.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <atomic>
#include <deque>
#include <vector>

namespace bmi::physics {

class AndroidSimClock {
public:
    static AndroidSimClock& get();

    void reset();
    int  consumeResyncWarning();

    // Pause granularity verification while synthetic ms-quantized test events are being injected
    void setSyntheticInputActive(bool active) {
        m_syntheticActive.store(active, std::memory_order_release);
    }

    // Called from CCScheduler::update (Priority::First) before external speedhacks scale dt
    void onSchedulerUpdate(double rawDt);

    // Called from GJBaseGameLayer::update (Priority::First) AFTER Speedhack/Timewarp,
    // BEFORE external TPS Bypass hooks quantize dt into integer steps
    void onGameUpdate(GJBaseGameLayer* gbl, double rawUpdateDt);

    // Called on every PlayLayer GJBaseGameLayer::getModifiedDelta (including 0-step frames)
    void onGetModifiedDelta(
        PlayLayer* pl,
        double rawGameDt,
        double modifiedDelta,
        float timewarp,
        bool cbfDisabled
    );

    bool tryBuildStepQueue(
        PlayLayer* pl,
        int stepCount,
        double modifiedDelta,
        float timewarp,
        double currentFrameTime,
        double& lastFrameTime,
        bool& firstFrame,
        bool& skipUpdate,
        std::vector<PlayerButtonCommand>& inputVector,
        std::deque<Step>& stepQueue
    );

private:
    AndroidSimClock() = default;
    void inspectTimestampGranularity(double tsSec);

    double            m_simClock         = 0.0;
    double            m_rawFrameDt       = 0.0;
    double            m_argFrameDt       = 0.0;
    double            m_rawUpdateDt      = 0.0;
    double            m_lastRawGameDt    = 0.0;
    bool              m_hasUpdateDt      = false;
    bool              m_gmdCalledFrame   = true;
    bool              m_lastInputQuant   = false;
    int               m_quantStreak      = 0;
    int               m_diagFrames       = 0;
    int               m_resyncCountRun   = 0;
    int               m_pendingResyncCnt = 0;

    struct ClockEpoch {
        PlayLayer* pl             = nullptr;
        double     totalScale     = 1.0;
        double     effectiveTps   = 240.0;
        double     inputWindowSec = 0.0;
        bool       useHiddenExtra = false;
        bool       valid          = false;
    };

    double            m_totalScale       = 1.0;
    bool              m_hasValidScale    = false;
    ClockEpoch        m_epoch{};

    // Tracks hidden TPS-bypass remainder when a mod does not update PlayLayer::m_extraDelta
    double            m_estExtraDelta    = 0.0;
    double            m_prevPlExtra      = 0.0;
    double            m_lastStepGameDt   = 1.0 / 240.0;
    bool              m_hasPrevPlExtra   = false;
    bool              m_useHiddenExtra   = false;
    bool              m_extraInit        = false;

    int               m_tsSamples        = 0;
    int               m_subMsSamples     = 0;
    bool              m_tsVerified       = false;
    std::atomic<bool> m_syntheticActive{false};
};

} // namespace bmi::physics
