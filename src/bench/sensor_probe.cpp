#include "sensor_probe.hpp"
#include "../core/clock.hpp"
#include "../core/limits.hpp"
#include "../platform/android/touch_bridge.hpp"
#include <Geode/Geode.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace bmi::bench {

namespace {

double percentile(const std::vector<double>& sorted, double p) {
    if (sorted.empty()) return 0.0;
    double idx  = p * static_cast<double>(sorted.size() - 1);
    size_t lo   = static_cast<size_t>(std::floor(idx));
    size_t hi   = static_cast<size_t>(std::ceil(idx));
    double frac = idx - static_cast<double>(lo);
    return sorted[lo] * (1.0 - frac) + sorted[hi] * frac;
}

} // namespace

SensorProbe& SensorProbe::get() {
    static SensorProbe inst;
    return inst;
}

bool SensorProbe::start(double durationSec) {
    if (m_running) return false;
    auto& bridge = bmi::platform::TouchBridge::get();
    if (!bridge.isReady()) return false;
    if (!bridge.startTouchProbe()) return false;

    m_running     = true;
    m_durationSec = std::clamp(durationSec, 2.0, 15.0);
    m_startNs     = bmi::clock::nowMonotonicNs();
    m_liveSamples = 0;
    m_pollDiv     = 0;
    m_lastResult  = {};
    geode::log::info("BMI SensorProbe: started ({:.1f}s)", m_durationSec);
    return true;
}

void SensorProbe::cancel() {
    if (!m_running) return;
    m_running = false;
    bmi::platform::TouchBridge::get().stopTouchProbe();
    geode::log::info("BMI SensorProbe: cancelled");
}

double SensorProbe::remainingSec() const {
    if (!m_running) return 0.0;
    double elapsed = static_cast<double>(bmi::clock::nowMonotonicNs() - m_startNs) / 1e9;
    return std::max(0.0, m_durationSec - elapsed);
}

void SensorProbe::tick() {
    if (!m_running) return;
    double elapsed = static_cast<double>(bmi::clock::nowMonotonicNs() - m_startNs) / 1e9;
    if ((++m_pollDiv & 7) == 0) {
        m_liveSamples = bmi::platform::TouchBridge::get().getTouchProbeSampleCount();
    }
    if (elapsed >= m_durationSec) {
        finishAndAnalyze();
    }
}

void SensorProbe::finishAndAnalyze() {
    m_running = false;
    auto& bridge = bmi::platform::TouchBridge::get();
    bridge.stopTouchProbe();

    std::vector<bmi::platform::RawTouchSample> samples;
    int packets = 0;
    bridge.fetchTouchProbeSamples(samples, packets);

    SensorProbeResult res{};
    res.usesNanos    = bridge.usesNanos();
    res.durationSec  = static_cast<double>(bmi::clock::nowMonotonicNs() - m_startNs) / 1e9;
    res.totalSamples = static_cast<int>(samples.size());
    res.packetCount  = packets;
    res.batchRatio   = (packets > 0) ? (static_cast<double>(samples.size()) / static_cast<double>(packets)) : 1.0;

    std::vector<double> moveDeltasMs;
    std::vector<double> deliveryMs;
    moveDeltasMs.reserve(samples.size());
    deliveryMs.reserve(samples.size());

    int64_t prevMoveEvNs = 0;
    for (auto const& s : samples) {
        if (s.action == 0 || s.action == 1 || s.action == 2 || s.action == 5 || s.action == 6) {
            if (s.recvNs >= s.eventNs) {
                double dMs = static_cast<double>(s.recvNs - s.eventNs) / 1e6;
                if (dMs >= 0.0 && dMs <= 60.0) {
                    deliveryMs.push_back(dMs);
                }
            }
        }

        if (s.action == 2 || s.action == 102) {
            if (prevMoveEvNs > 0 && s.eventNs > prevMoveEvNs) {
                double dtMs = static_cast<double>(s.eventNs - prevMoveEvNs) / 1e6;
                if (dtMs >= bmi::limits::kProbeMinDeltaMs && dtMs <= bmi::limits::kProbeMaxDeltaMs) {
                    moveDeltasMs.push_back(dtMs);
                }
            }
            prevMoveEvNs = s.eventNs;
        } else if (s.action == 0 || s.action == 1) {
            prevMoveEvNs = 0;
        }
    }

    if (deliveryMs.size() >= 10) {
        std::sort(deliveryMs.begin(), deliveryMs.end());
        res.deliverySamples = static_cast<int>(deliveryMs.size());
        res.deliveryP50Ms   = percentile(deliveryMs, 0.50);
        res.deliveryP95Ms   = percentile(deliveryMs, 0.95);
        res.deliveryMaxMs   = deliveryMs.back();
        res.valid           = true;
    }

    if (moveDeltasMs.size() >= 10) {
        std::sort(moveDeltasMs.begin(), moveDeltasMs.end());
        res.pollingIntervals = static_cast<int>(moveDeltasMs.size());
        double dtP50 = percentile(moveDeltasMs, 0.50);
        double dtP05 = percentile(moveDeltasMs, 0.05);
        res.pollingMedianHz = (dtP50 > 0.05) ? (1000.0 / dtP50) : 0.0;
        res.pollingP95Hz    = (dtP05 > 0.05) ? (1000.0 / dtP05) : 0.0;
    }

    if (!res.valid) {
        res.verdict = ProbeVerdict::Red;
        res.summary = "Too few touch samples collected. Move your finger continuously across the screen during the 5s test.";
    } else {
        double rawRec  = res.deliveryP95Ms + (res.usesNanos ? 0.35 : 0.65);
        double rounded = std::ceil(rawRec * 10.0) / 10.0;
        res.recommendedWindowMs = std::clamp(
            rounded,
            bmi::limits::kProbeRecWindowMinMs,
            bmi::limits::kProbeRecWindowMaxMs
        );

        if (res.deliveryP95Ms <= 1.8 && res.batchRatio <= 1.25) {
            res.verdict = ProbeVerdict::Green;
            res.summary = "Excellent: low-latency unbuffered 1:1 touch delivery.";
        } else if (res.deliveryP95Ms <= 4.0) {
            res.verdict = ProbeVerdict::Yellow;
            res.summary = (res.batchRatio > 1.35)
                ? "Moderate: touch batching detected; enable Unbuffered Touch if supported."
                : "Good/Moderate delivery jitter; apply recommended Input Window.";
        } else {
            res.verdict = ProbeVerdict::Red;
            res.summary = "High touch delivery delay (VSync batching or heavy system load).";
        }
    }

    m_lastResult = res;
    geode::log::info(
        "BMI SensorProbe done: samples={} packets={} batch={:.2f} poll={:.0f}Hz(p95={:.0f}Hz) deliv(p50={:.2f}/p95={:.2f}/max={:.2f}ms) recWin={:.1f}ms",
        res.totalSamples, res.packetCount, res.batchRatio,
        res.pollingMedianHz, res.pollingP95Hz,
        res.deliveryP50Ms, res.deliveryP95Ms, res.deliveryMaxMs,
        res.recommendedWindowMs
    );
}

} // namespace bmi::bench
