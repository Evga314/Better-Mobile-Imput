#include "trace_collector.hpp"
#include "../core/clock.hpp"
#include <Geode/Geode.hpp>
#include <Geode/binding/PlayerObject.hpp>
#include <algorithm>
#include <fstream>
#include <unistd.h>

namespace bmi::bench {

TraceCollector& TraceCollector::get() {
    static TraceCollector inst;
    return inst;
}

void TraceCollector::clearBuffers() {
    m_events.clear();
    m_frames.clear();
    m_pending.clear();
    m_events.reserve(4096);
    m_frames.reserve(8192);
}

void TraceCollector::startInternal() {
    if (m_fileActive) return;
    m_internalActive = true;
    clearBuffers();
    geode::log::info("BMI-Trace: internal capture started");
}

void TraceCollector::stopInternal(std::vector<TraceEvent>& outEvents, std::vector<TraceFrame>& outFrames) {
    outEvents.clear();
    outFrames.clear();
    if (!m_internalActive) return;
    m_internalActive = false;
    outEvents = std::move(m_events);
    outFrames = std::move(m_frames);
    m_events.clear();
    m_frames.clear();
    m_pending.clear();
    geode::log::info("BMI-Trace: internal capture stopped ({} events, {} frames)", outEvents.size(), outFrames.size());
}

void TraceCollector::cancelInternal() {
    if (!m_internalActive) return;
    m_internalActive = false;
    m_events.clear();
    m_frames.clear();
    m_pending.clear();
}

void TraceCollector::poll() {
    if (m_internalActive) return;
    if ((++m_pollDiv & 7) != 0) return;
    if (m_armPath.empty()) {
        auto dir   = geode::Mod::get()->getConfigDir();
        m_armPath  = (dir / "trace.arm").string();
        m_donePath = (dir / "trace.done").string();
        m_evPath   = (dir / "trace_events.csv").string();
        m_frPath   = (dir / "trace_frames.csv").string();
    }
    bool armed = (access(m_armPath.c_str(), F_OK) == 0);
    if (armed && !m_fileActive) {
        m_fileActive = true;
        clearBuffers();
        unlink(m_donePath.c_str());
        geode::log::info("BMI-Trace: started ({})", m_armPath);
    } else if (!armed && m_fileActive) {
        m_fileActive = false;
        flushToDisk();
    }
}

void TraceCollector::onReset() {
    m_rxTimes.clear();
    m_pending.clear();
}

void TraceCollector::onRx(size_t newCount, size_t totalQueued, double nowSec) {
    if (!isActive()) return;
    if (newCount > 0) m_rxTimes.insert(m_rxTimes.end(), newCount, nowSec);
    if (m_rxTimes.size() < totalQueued) m_rxTimes.resize(totalQueued, nowSec);
}

void TraceCollector::onSched(size_t idx, double ts, double tSched, double frac, bool push, int stepIdx, int stepCount, bool clamped) {
    if (!isActive() || m_pending.size() >= 512) return;
    double tRx = (idx < m_rxTimes.size()) ? m_rxTimes[idx] : tSched;
    m_pending.push_back({ts, tRx, tSched, 0.0, frac, 0.f, 0.f, push ? 1 : 0, stepIdx, stepCount, clamped ? 1 : 0});
}

void TraceCollector::onConsume(int count) {
    if (!isActive()) return;
    if (count > 0) {
        m_rxTimes.erase(m_rxTimes.begin(), m_rxTimes.begin() + std::min<size_t>(static_cast<size_t>(count), m_rxTimes.size()));
    }
}

void TraceCollector::onExec(PlayLayer* pl) {
    if (!isActive() || m_pending.empty() || m_events.size() >= 8192) return;
    auto ev = m_pending.front();
    m_pending.pop_front();
    ev.tExec = bmi::clock::nowMonotonicSec();
    if (pl && pl->m_player1) {
        ev.px = pl->m_player1->m_position.x;
        ev.py = pl->m_player1->m_position.y;
    }
    m_events.push_back(ev);
}

void TraceCollector::onFrame(double tFrame, double dtRealMs, double modDtMs, double extraMs, double simLagMs, double phaseErrMs, PlayLayer* pl, int stepCount, int resync) {
    if (!isActive() || m_frames.size() >= 16384) return;
    float px = (pl && pl->m_player1) ? pl->m_player1->m_position.x : 0.f;
    float py = (pl && pl->m_player1) ? pl->m_player1->m_position.y : 0.f;
    m_frames.push_back({tFrame, dtRealMs, modDtMs, extraMs, simLagMs, phaseErrMs, px, py, stepCount, resync});
}

void TraceCollector::flushToDisk() {
    std::ofstream ef(m_evPath);
    ef.setf(std::ios::fixed);
    ef.precision(6);
    ef << "t_evdev,t_rx,t_sched,t_exec,sub_frac,px,py,push,step_idx,step_count,clamped\n";
    for (auto const& e : m_events) {
        ef << e.tEv << "," << e.tRx << "," << e.tSched << "," << e.tExec << ","
           << e.subFrac << "," << e.px << "," << e.py << "," << e.push << ","
           << e.stepIdx << "," << e.stepCount << "," << e.clamped << "\n";
    }
    std::ofstream ff(m_frPath);
    ff.setf(std::ios::fixed);
    ff.precision(6);
    ff << "t_frame,dt_real_ms,mod_dt_ms,extra_ms,sim_lag_ms,phase_err_ms,px,py,step_count,resync\n";
    for (auto const& r : m_frames) {
        ff << r.tFrame << "," << r.dtRealMs << "," << r.modDtMs << "," << r.extraMs << ","
           << r.simLagMs << "," << r.phaseErrMs << "," << r.px << "," << r.py << ","
           << r.stepCount << "," << r.resync << "\n";
    }
    std::ofstream df(m_donePath);
    df << m_events.size() << "," << m_frames.size() << "\n";
    geode::log::info("BMI-Trace: flushed {} events, {} frames", m_events.size(), m_frames.size());
    m_events.clear();
    m_frames.clear();
    m_pending.clear();
}

} // namespace bmi::bench
