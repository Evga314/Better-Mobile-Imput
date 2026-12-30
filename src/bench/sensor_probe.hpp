#pragma once
#include <cstdint>
#include <string>

namespace bmi::bench {

enum class ProbeVerdict : uint8_t {
    None = 0,
    Green,
    Yellow,
    Red,
    Perfect
};

struct SensorProbeResult {
    bool   valid               = false;
    bool   usesNanos           = false;
    double durationSec         = 0.0;
    int    totalSamples        = 0;
    int    packetCount         = 0;
    double batchRatio          = 1.0;

    // Estimated touch polling rate (from consecutive MOVE / historical MOVE intervals)
    double pollingMedianHz     = 0.0;
    double pollingP95Hz        = 0.0;
    int    pollingIntervals    = 0;

    // Kernel -> Game (View.onTouch) delivery latency on primary events
    double deliveryP50Ms       = 0.0;
    double deliveryP95Ms       = 0.0;
    double deliveryMaxMs       = 0.0;
    int    deliverySamples     = 0;

    // Actionable recommendation
    double       recommendedWindowMs = 0.0;
    ProbeVerdict verdict             = ProbeVerdict::None;
    std::string  summary;
};

class SensorProbe {
public:
    static SensorProbe& get();

    bool start(double durationSec = 5.0);
    void cancel();
    void tick();

    bool   isRunning() const { return m_running; }
    double remainingSec() const;
    int    liveSampleCount() const { return m_liveSamples; }

    const SensorProbeResult& lastResult();
    bool     hasResult();
    uint64_t resultRevision() const { return m_resultRev; }

private:
    SensorProbe() = default;
    void ensureSavedLoaded();
    void saveLastResult();
    void finishAndAnalyze();

    bool              m_running     = false;
    bool              m_savedLoaded = false;
    int64_t           m_startNs     = 0;
    double            m_durationSec = 5.0;
    int               m_liveSamples = 0;
    int               m_pollDiv     = 0;
    uint64_t          m_resultRev   = 0;
    SensorProbeResult m_lastResult{};
};

} // namespace bmi::bench
