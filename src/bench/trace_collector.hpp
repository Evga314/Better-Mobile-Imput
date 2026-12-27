#pragma once
#include <Geode/binding/PlayLayer.hpp>
#include <deque>
#include <string>
#include <vector>

namespace bmi::bench {

struct TraceEvent {
    double tEv       = 0.0;
    double tRx       = 0.0;
    double tSched    = 0.0;
    double tExec     = 0.0;
    double subFrac   = 0.0;
    float  px        = 0.f;
    float  py        = 0.f;
    int    push      = 0;
    int    stepIdx   = 0;
    int    stepCount = 0;
    int    clamped   = 0;
};

struct TraceFrame {
    double tFrame     = 0.0;
    double dtRealMs   = 0.0;
    double modDtMs    = 0.0;
    double extraMs    = 0.0;
    double simLagMs   = 0.0;
    double phaseErrMs = 0.0;
    float  px         = 0.f;
    float  py         = 0.f;
    int    stepCount  = 0;
    int    resync     = 0;
};

class TraceCollector {
public:
    static TraceCollector& get();

    // External dev trigger (configDir/trace.arm -> CSV dump; zero overhead when absent)
    void poll();

    // In-memory capture for built-in WaveRunner (GLThread only)
    void startInternal();
    void stopInternal(std::vector<TraceEvent>& outEvents, std::vector<TraceFrame>& outFrames);
    void cancelInternal();

    void onReset();
    void onRx(size_t newCount, size_t totalQueued, double nowSec);
    void onSched(size_t idx, double ts, double tSched, double frac, bool push, int stepIdx, int stepCount, bool clamped);
    void onConsume(int count);
    void onExec(PlayLayer* pl);
    void onFrame(double tFrame, double dtRealMs, double modDtMs, double extraMs, double simLagMs, double phaseErrMs, PlayLayer* pl, int stepCount, int resync);

    bool isActive() const { return m_fileActive || m_internalActive; }

private:
    TraceCollector() = default;
    void flushToDisk();
    void clearBuffers();

    bool m_fileActive     = false;
    bool m_internalActive = false;
    int  m_pollDiv        = 0;
    std::string m_armPath;
    std::string m_donePath;
    std::string m_evPath;
    std::string m_frPath;

    std::vector<double>     m_rxTimes;
    std::vector<TraceEvent> m_events;
    std::vector<TraceFrame> m_frames;
    std::deque<TraceEvent>  m_pending;
};

} // namespace bmi::bench
