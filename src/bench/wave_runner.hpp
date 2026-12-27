#pragma once
#include "sensor_probe.hpp"
#include "../sync/frame_pacer.hpp"
#include <atomic>
#include <cstdint>
#include <string>
#include <thread>

namespace bmi::bench {

enum class WavePreset : uint8_t {
    Standard = 0,   // 37.3ms hold / 37.3ms release, 60 cycles (~4.5s)
    MicroClick,     // 12.0ms hold / 12.0ms release, 100 cycles (~2.4s)
    FastTap         //  8.0ms hold / 50.0ms release, 60 cycles (~3.5s)
};

enum class WaveRunState : uint8_t {
    Idle = 0,
    Armed,          // Waiting for active unpaused PlayLayer
    Warmup,         // Letting SimClock & FramePacer settle (0.5s)
    Running,        // Injecting synthetic touches & capturing trace
    Finished
};

struct WaveTestResult {
    bool         valid          = false;
    WavePreset   preset         = WavePreset::Standard;
    double       holdMs         = 0.0;
    double       releaseMs      = 0.0;
    int          plannedCycles  = 0;
    int          injectedEdges  = 0;
    int          executedEvents = 0;
    int          clampedEvents  = 0;
    double       clampedPct     = 0.0;

    // Event timing (populated when CBF Precision Fix is active)
    double       evToExecP50Ms  = 0.0;
    double       evToExecP95Ms  = 0.0;
    double       evToExecMaxMs  = 0.0;
    double       rxToExecP95Ms  = 0.0;

    // Frame & SimClock stability
    int          frameCount     = 0;
    double       avgFps         = 0.0;
    double       dtP95Ms        = 0.0;
    double       dtMaxMs        = 0.0;
    double       phaseErrMaxMs  = 0.0;
    int          resyncCount    = 0;

    // FramePacer deltas during run
    int          hwHz           = 0;
    int          latchMissDelta = 0;
    int          overrunDelta   = 0;
    int          drainDelta     = 0;
    double       a2pMs          = 0.0;
    double       l2pMs          = 0.0;
    double       waitMs         = 0.0;

    bool         abortedByDeath = false;
    bool         abortedByPause = false;
    bool         cbfWasActive   = false;
    ProbeVerdict verdict        = ProbeVerdict::None;
    std::string  summary;
};

class WaveRunner {
public:
    static WaveRunner& get();

    // Arm the test: starts automatically once inside an active unpaused PlayLayer
    bool arm(WavePreset preset = WavePreset::Standard);
    void cancel();
    void tick();

    WaveRunState state() const { return m_state; }
    bool isBusy() const {
        return m_state == WaveRunState::Armed ||
               m_state == WaveRunState::Warmup ||
               m_state == WaveRunState::Running;
    }
    int injectedSoFar() const { return m_injectedEdges.load(std::memory_order_relaxed); }
    int plannedEdges() const { return m_cycles * 2; }

    const WaveTestResult& lastResult() const { return m_lastResult; }
    bool hasResult() const { return m_lastResult.valid; }

private:
    WaveRunner() = default;
    ~WaveRunner();

    void beginInjection();
    void stopThread();
    void finalize(bool abortedByDeath, bool abortedByPause);
    void injectorThreadFunc();

    WaveRunState m_state        = WaveRunState::Idle;
    WavePreset   m_preset       = WavePreset::Standard;
    double       m_holdMs       = 37.3;
    double       m_releaseMs    = 37.3;
    int          m_cycles       = 60;
    int64_t      m_warmupEndNs  = 0;
    int64_t      m_runStartNs   = 0;
    int64_t      m_finishWaitNs = 0;
    bmi::sync::SyncSnapshot m_startSync{};

    std::thread       m_thread;
    std::atomic<bool> m_stopFlag{false};
    std::atomic<bool> m_threadDone{false};
    std::atomic<int>  m_injectedEdges{0};

    WaveTestResult m_lastResult{};
};

const char* wavePresetName(WavePreset preset);

} // namespace bmi::bench
