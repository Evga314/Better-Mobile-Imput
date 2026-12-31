#include "live_runner.hpp"
#include "trace_collector.hpp"
#include "wave_runner.hpp"
#include "../core/clock.hpp"
#include "../core/config.hpp"
#include "../core/limits.hpp"
#include "../platform/android/touch_bridge.hpp"
#include "../ui/i18n.hpp"
#include "../ui/widgets.hpp"
#include <Geode/Geode.hpp>
#include <Geode/binding/PlayerObject.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

using namespace geode::prelude;

namespace bmi::bench {

std::atomic<bool> LiveRunner::s_recordingWork{false};

namespace {

constexpr size_t  kMaxLiveFrames       = 60000u;
constexpr int64_t kStartGraceNs        = 500'000'000LL; // 0.50s settle after level start / unpause
constexpr int64_t kRespawnGraceNs      = 350'000'000LL; // 0.35s settle after each respawn reset

double percentile(const std::vector<double>& sorted, double p) {
    if (sorted.empty()) return 0.0;
    double idx  = p * static_cast<double>(sorted.size() - 1);
    size_t lo   = static_cast<size_t>(std::floor(idx));
    size_t hi   = static_cast<size_t>(std::ceil(idx));
    double frac = idx - static_cast<double>(lo);
    return sorted[lo] * (1.0 - frac) + sorted[hi] * frac;
}

struct OlsLine {
    double intercept = 0.0;
    double slope     = 0.0;
};

OlsLine fitOls(const std::vector<double>& xs, const std::vector<double>& ys) {
    const size_t n = std::min(xs.size(), ys.size());
    if (n < 2) return OlsLine{(n == 1) ? ys[0] : 0.0, 0.0};
    double sx = 0.0, sy = 0.0;
    for (size_t i = 0; i < n; ++i) {
        sx += xs[i];
        sy += ys[i];
    }
    const double mx = sx / static_cast<double>(n);
    const double my = sy / static_cast<double>(n);
    double num = 0.0, den = 0.0;
    for (size_t i = 0; i < n; ++i) {
        double dx = xs[i] - mx;
        num += dx * (ys[i] - my);
        den += dx * dx;
    }
    double b = (den > 1e-12) ? (num / den) : 0.0;
    return OlsLine{my - b * mx, b};
}

double getAndroidTsFactor() {
    static double factor = []() {
        VersionInfo ver = Loader::get()->getVersion();
        return (ver.getMajor() == 5 && ver.getMinor() <= 3) ? 1000.0 : 1.0;
    }();
    return factor;
}

int verdictRank(ProbeVerdict v) {
    switch (v) {
        case ProbeVerdict::None:    return 0;
        case ProbeVerdict::Perfect: return 1;
        case ProbeVerdict::Green:   return 2;
        case ProbeVerdict::Yellow:  return 3;
        case ProbeVerdict::Red:     return 4;
    }
    return 0;
}

const char* shortVerdictStr(ProbeVerdict v) {
    switch (v) {
        case ProbeVerdict::None:    return "N/A";
        case ProbeVerdict::Perfect: return "PERFECT";
        case ProbeVerdict::Green:   return "GOOD";
        case ProbeVerdict::Yellow:  return "WARN";
        case ProbeVerdict::Red:     return "ISSUE";
    }
    return "N/A";
}

std::string joinParts(const std::vector<std::string>& items) {
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i > 0) out += ", ";
        out += items[i];
    }
    return out;
}

} // namespace

const char* liveTimestampKindName(LiveTimestampKind kind) {
    switch (kind) {
        case LiveTimestampKind::None:         return "No inputs";
        case LiveTimestampKind::Nanoseconds:  return "ns (sub-ms)";
        case LiveTimestampKind::Milliseconds: return "1 ms";
        case LiveTimestampKind::MissingZero:  return "Missing (0)";
    }
    return "No inputs";
}

LiveRunner& LiveRunner::get() {
    static LiveRunner inst;
    return inst;
}

bool LiveRunner::armCurrent() {
    if (isBusy()) return false;

    if (WaveRunner::get().isBusy()) {
        WaveRunner::get().cancel();
    }

    m_pausedByDeath    = false;
    m_inFrameGrace     = false;
    m_frameGraceEndNs  = 0;
    m_activeElapsedNs  = 0;
    m_prevFrameNs      = 0;
    m_attemptsCount    = 1;
    m_buttonEvents     = 0;
    m_zeroTsEvents     = 0;
    m_subMsTsEvents    = 0;
    m_lastSeenBtnEvNs  = -1;
    m_hadLastBtn       = false;
    m_sawAnchorLock    = false;
    m_inWaveSeg        = false;
    m_syncSegActive    = false;
    m_accLatchMiss     = 0;
    m_accOverruns      = 0;
    m_accDrains        = 0;
    m_highWaitStreak   = 0;
    m_syncDriftSeen    = false;

    m_segEdges.clear();
    m_segTrail.clear();
    m_segFrames.clear();
    m_waveClickAbsErrMs.clear();
    m_frameDts.clear();
    m_workSamplesMs.clear();
    m_kernelToGlMs.clear();

    m_state = LiveRunState::Armed;
    log::info("BMI LiveRunner: armed (until pause)");
    return true;
}

void LiveRunner::cancel() {
    s_recordingWork.store(false, std::memory_order_release);
    m_capturingTrail.store(false, std::memory_order_release);
    if (!isBusy()) return;

    bmi::platform::TouchBridge::get().stopLiveTapCapture();
    TraceCollector::get().cancelInternal();

    m_segEdges.clear();
    m_segTrail.clear();
    m_segFrames.clear();
    m_waveClickAbsErrMs.clear();
    m_frameDts.clear();
    m_workSamplesMs.clear();
    m_kernelToGlMs.clear();
    m_syncSegActive = false;

    m_state = LiveRunState::Idle;
    log::info("BMI LiveRunner: cancelled");
}

void LiveRunner::pauseSyncSegment() {
    if (!m_syncSegActive) return;
    auto snap = bmi::sync::FramePacer::get().snapshot();
    m_accLatchMiss += std::max(0, snap.latchMissCnt - m_segStartSync.latchMissCnt);
    m_accOverruns  += std::max(0, snap.overrunCnt - m_segStartSync.overrunCnt);
    m_accDrains    += std::max(0, snap.drainCnt - m_segStartSync.drainCnt);
    m_syncSegActive = false;
    m_highWaitStreak = 0;
    s_recordingWork.store(false, std::memory_order_release);
}

void LiveRunner::resumeSyncSegment() {
    m_segStartSync  = bmi::sync::FramePacer::get().snapshot();
    m_sawAnchorLock = m_sawAnchorLock || m_segStartSync.anchorActive;
    m_syncSegActive = true;
    s_recordingWork.store(true, std::memory_order_release);
}

void LiveRunner::beginSession(PlayLayer* pl, int64_t nowNs) {
    m_activeElapsedNs = 0;
    m_prevFrameNs     = 0;
    m_pausedByDeath   = false;
    m_attemptsCount   = 1;
    m_inWaveSeg       = false;
    m_syncSegActive   = false;
    m_accLatchMiss    = 0;
    m_accOverruns     = 0;
    m_accDrains       = 0;
    m_highWaitStreak  = 0;
    m_syncDriftSeen   = false;

    // 0.50s frame-pacing grace window so GD's level-start / unpause hitch doesn't skew FPS/Overruns
    m_inFrameGrace    = true;
    m_frameGraceEndNs = nowNs + kStartGraceNs;

    m_frameDts.clear();
    m_frameDts.reserve(4096u);
    m_workSamplesMs.clear();
    m_workSamplesMs.reserve(4096u);
    m_kernelToGlMs.clear();
    m_kernelToGlMs.reserve(512u);
    m_waveClickAbsErrMs.clear();
    m_waveClickAbsErrMs.reserve(512u);

    bmi::platform::TouchBridge::get().startLiveTapCapture();
    TraceCollector::get().startInternal();
    s_recordingWork.store(false, std::memory_order_release);
    m_capturingTrail.store(true, std::memory_order_release);

    m_state = LiveRunState::Running;
    log::info("BMI LiveRunner: live capture started (until pause, 0.5s frame settle)");
    (void)pl;
}

void LiveRunner::onAnchorWorkSample(double workMs) {
    if (!s_recordingWork.load(std::memory_order_relaxed)) return;
    if (m_state != LiveRunState::Running || m_pausedByDeath || m_inFrameGrace) return;
    if (m_workSamplesMs.size() >= kMaxLiveFrames) return;
    if (workMs >= 0.15 && workMs <= 100.0) {
        m_workSamplesMs.push_back(workMs);
        m_sawAnchorLock = true;
    }
}

void LiveRunner::onTrailPoint(float x, float y) {
    if (!m_capturingTrail.load(std::memory_order_relaxed)) return;
    if (!m_inWaveSeg || m_pausedByDeath) return;
    if (m_segTrail.size() >= 60000u) return;
    m_segTrail.push_back(TrailPoint{x, y, static_cast<int>(m_segEdges.size())});
}

void LiveRunner::flushWaveSegment() {
    if (!m_inWaveSeg) return;
    m_inWaveSeg = false;

    if (m_segFrames.size() >= 6 && m_segTrail.size() >= 6 && m_segEdges.size() >= 6) {
        std::vector<double> fTs;
        std::vector<double> fXs;
        fTs.reserve(m_segFrames.size());
        fXs.reserve(m_segFrames.size());
        const int64_t t0 = m_segFrames.front().tNs;
        bool monoX = true;
        for (size_t i = 0; i < m_segFrames.size(); ++i) {
            if (i > 0 && m_segFrames[i].x < m_segFrames[i - 1].x - 1.0f) {
                monoX = false;
                break;
            }
            fTs.push_back(static_cast<double>(m_segFrames[i].tNs - t0) / 1e6);
            fXs.push_back(static_cast<double>(m_segFrames[i].x));
        }

        const double vxUnitsPerMs = monoX ? fitOls(fTs, fXs).slope : 0.0;
        if (vxUnitsPerMs > 1e-4) {
            struct WaveLeg {
                double x0       = 0.0;
                double x1       = 0.0;
                int    dir      = 0;
                int    startCnt = 0;
                int    endCnt   = 0;
            };

            std::vector<WaveLeg> legs;
            legs.reserve(m_segEdges.size() + 8u);

            double prevX   = static_cast<double>(m_segTrail[0].x);
            double prevY   = static_cast<double>(m_segTrail[0].y);
            int    prevCnt = m_segTrail[0].edgeCnt;
            for (size_t i = 1; i < m_segTrail.size(); ++i) {
                double curX   = static_cast<double>(m_segTrail[i].x);
                double curY   = static_cast<double>(m_segTrail[i].y);
                int    curCnt = m_segTrail[i].edgeCnt;
                double dx     = curX - prevX;
                if (dx < 0.02) {
                    if (dx < -1.0) break;
                    continue;
                }
                double slope = (curY - prevY) / dx;
                int dir = (slope > 0.35) ? 1 : ((slope < -0.35) ? -1 : 0);
                if (!legs.empty() && legs.back().dir == dir) {
                    legs.back().x1     = curX;
                    legs.back().endCnt = curCnt;
                } else {
                    legs.push_back(WaveLeg{prevX, curX, dir, prevCnt, curCnt});
                }
                prevX   = curX;
                prevY   = curY;
                prevCnt = curCnt;
            }

            std::vector<double> kernDurMs;
            std::vector<bool>   kernIsHold;
            kernDurMs.reserve(m_segEdges.size());
            kernIsHold.reserve(m_segEdges.size());
            for (size_t k = 0; k + 1 < m_segEdges.size(); ++k) {
                if (m_segEdges[k].push == m_segEdges[k + 1].push) continue;
                double dMs = static_cast<double>(m_segEdges[k + 1].eventNs - m_segEdges[k].eventNs) / 1e6;
                if (dMs >= 2.0 && dMs <= 2000.0) {
                    kernDurMs.push_back(dMs);
                    kernIsHold.push_back(m_segEdges[k].push);
                }
            }

            std::vector<std::vector<WaveLeg>> chunks;
            std::vector<WaveLeg> curChunk;
            for (size_t i = 1; i + 1 < legs.size(); ++i) {
                int d = legs[i].dir;
                bool cleanInterior = (d != 0 && legs[i - 1].dir == -d && legs[i + 1].dir == -d);
                if (!cleanInterior) {
                    if (curChunk.size() >= 4) chunks.push_back(std::move(curChunk));
                    curChunk.clear();
                    continue;
                }
                if (!curChunk.empty()) {
                    bool noEdgeAdvance = (legs[i].startCnt == curChunk.back().startCnt &&
                                          legs[i].endCnt == curChunk.back().endCnt);
                    if (noEdgeAdvance) {
                        if (curChunk.size() >= 4) chunks.push_back(std::move(curChunk));
                        curChunk.clear();
                    }
                }
                curChunk.push_back(legs[i]);
            }
            if (curChunk.size() >= 4) chunks.push_back(std::move(curChunk));

            if (!chunks.empty() && kernDurMs.size() >= 4) {
                for (auto const& clean : chunks) {
                    double bestMed = 1e9;
                    int    bestOff = 0;
                    int    bestPol = 1;
                    size_t bestN   = 0;

                    int approxBase = std::max(0, clean.front().startCnt - 4);
                    int approxMax  = static_cast<int>(kernDurMs.size());
                    int offLo      = std::max(-static_cast<int>(clean.size()), approxBase - 14);
                    int offHi      = std::min(approxMax, approxBase + 14);

                    for (int pol : {1, -1}) {
                        for (int off = offLo; off <= offHi; ++off) {
                            std::vector<double> diffs;
                            diffs.reserve(clean.size());
                            bool polarityOk = true;
                            for (size_t i = 0; i < clean.size(); ++i) {
                                int ki = static_cast<int>(i) + off;
                                if (ki < 0 || ki >= static_cast<int>(kernDurMs.size())) continue;
                                if ((clean[i].dir == pol) != kernIsHold[static_cast<size_t>(ki)]) {
                                    polarityOk = false;
                                    break;
                                }
                                double waveMs = (clean[i].x1 - clean[i].x0) / vxUnitsPerMs;
                                diffs.push_back(std::abs(waveMs - kernDurMs[static_cast<size_t>(ki)]));
                            }
                            if (!polarityOk || diffs.size() < 4) continue;
                            std::sort(diffs.begin(), diffs.end());
                            double med = percentile(diffs, 0.50);
                            if (med < bestMed || (std::abs(med - bestMed) < 0.02 && diffs.size() > bestN)) {
                                bestMed = med;
                                bestOff = off;
                                bestPol = pol;
                                bestN   = diffs.size();
                            }
                        }
                    }

                    if (bestN >= 4 && bestMed <= 12.0) {
                        for (size_t i = 0; i < clean.size(); ++i) {
                            int ki = static_cast<int>(i) + bestOff;
                            if (ki < 0 || ki >= static_cast<int>(kernDurMs.size())) continue;
                            if ((clean[i].dir == bestPol) != kernIsHold[static_cast<size_t>(ki)]) continue;
                            double waveMs = (clean[i].x1 - clean[i].x0) / vxUnitsPerMs;
                            double errMs  = std::abs(waveMs - kernDurMs[static_cast<size_t>(ki)]);
                            if (errMs <= 25.0 && m_waveClickAbsErrMs.size() < 8192u) {
                                m_waveClickAbsErrMs.push_back(errMs);
                            }
                        }
                    }
                }
            }
        }
    }

    m_segEdges.clear();
    m_segTrail.clear();
    m_segFrames.clear();
}

void LiveRunner::onFrameStart(PlayLayer* pl, int64_t frameNowNs) {
    if (!isBusy()) return;

    const bool activePlay = pl && !pl->m_isPaused && !pl->m_hasCompletedLevel && !pl->m_playerDied;

    if (m_state == LiveRunState::Armed) {
        if (activePlay) {
            beginSession(pl, frameNowNs);
        }
        return;
    }

    if (m_state != LiveRunState::Running) return;

    if (!pl || pl->m_isPaused || pl->m_hasCompletedLevel) {
        finalize();
        return;
    }

    // Pause cleanly across deaths and give 0.35s frame-pacing grace after respawn
    if (pl->m_playerDied) {
        if (!m_pausedByDeath) {
            flushWaveSegment();
            pauseSyncSegment();
            m_pausedByDeath = true;
            m_inFrameGrace  = false;
            m_prevFrameNs   = 0;
        }
        return;
    }

    if (m_pausedByDeath) {
        m_pausedByDeath   = false;
        m_attemptsCount++;
        m_inFrameGrace    = true;
        m_frameGraceEndNs = frameNowNs + kRespawnGraceNs;
        m_prevFrameNs     = 0;
    }

    // Check if level-start / respawn frame-pacing settle period has completed
    if (m_inFrameGrace) {
        if (frameNowNs >= m_frameGraceEndNs) {
            m_inFrameGrace = false;
            m_prevFrameNs  = frameNowNs;
            resumeSyncSegment();
        }
    } else {
        if (m_prevFrameNs > 0) {
            int64_t dtNs = frameNowNs - m_prevFrameNs;
            double  dtMs = static_cast<double>(dtNs) / 1e6;
            if (dtMs > 0.1 && dtMs < 200.0) {
                m_activeElapsedNs += dtNs;
                if (m_frameDts.size() < kMaxLiveFrames) {
                    m_frameDts.push_back(dtMs);
                }
            }
        }
        m_prevFrameNs = frameNowNs;

        // Track sustained VSync queue buildup (matches Notify on Sync Drift threshold)
        if (m_syncSegActive) {
            auto snap = bmi::sync::FramePacer::get().snapshot();
            if (snap.anchorActive && snap.hwHz > 0) {
                double periodMs = 1000.0 / static_cast<double>(snap.hwHz);
                if (snap.waitMs > periodMs * 0.85) {
                    m_highWaitStreak++;
                    if (m_highWaitStreak >= 8) {
                        m_syncDriftSeen = true;
                    }
                } else {
                    m_highWaitStreak = 0;
                }
            }
        }
    }

    // Always capture real inputs & wave segments even during the brief frame-settle window
    const double tsFactor = getAndroidTsFactor();
    for (auto const& cmd : pl->m_queuedButtons) {
        if (cmd.m_isPlayer2 || cmd.m_button != PlayerButton::Jump) continue;
        int64_t evNs = 0;
        if (cmd.m_timestamp > 0.0) {
            evNs = static_cast<int64_t>(std::llround((cmd.m_timestamp / tsFactor) * 1e9));
        }

        if (evNs > 0 && m_hadLastBtn && evNs == m_lastSeenBtnEvNs && cmd.m_isPush == m_lastSeenBtnPush) {
            continue;
        }
        m_hadLastBtn      = true;
        m_lastSeenBtnEvNs = evNs;
        m_lastSeenBtnPush = cmd.m_isPush;
        m_buttonEvents++;

        if (evNs <= 0) {
            m_zeroTsEvents++;
        } else {
            if ((evNs % 1'000'000LL) != 0) {
                m_subMsTsEvents++;
            }
            double k2gl = static_cast<double>(frameNowNs - evNs) / 1e6;
            if (k2gl >= 0.0 && k2gl <= 100.0 && m_kernelToGlMs.size() < 16384u) {
                m_kernelToGlMs.push_back(k2gl);
            }
            if (m_inWaveSeg && m_segEdges.size() < 8192u) {
                if (m_segEdges.empty() || m_segEdges.back().push != cmd.m_isPush) {
                    m_segEdges.push_back(LiveEdge{evNs, cmd.m_isPush});
                }
            }
        }
    }

    if (auto* p1 = pl->m_player1) {
        if (p1->m_isDart) {
            if (!m_inWaveSeg) {
                m_inWaveSeg   = true;
                m_segSpeed    = p1->m_playerSpeed;
                m_segSize     = p1->m_vehicleSize;
                m_segTimewarp = pl->m_gameState.m_timeWarp;
                m_segEdges.clear();
                m_segTrail.clear();
                m_segFrames.clear();
                m_segTrail.push_back(TrailPoint{p1->getPositionX(), p1->getPositionY(), 0});
                m_segFrames.push_back(FramePosSample{frameNowNs, p1->getPositionX()});
            } else {
                bool changed = (std::abs(p1->m_playerSpeed - m_segSpeed) > 1e-3f) ||
                               (std::abs(p1->m_vehicleSize - m_segSize) > 1e-3f) ||
                               (std::abs(pl->m_gameState.m_timeWarp - m_segTimewarp) > 1e-3f);
                if (changed) {
                    flushWaveSegment();
                } else if (m_segFrames.size() < 30000u) {
                    m_segFrames.push_back(FramePosSample{frameNowNs, p1->getPositionX()});
                }
            }
        } else if (m_inWaveSeg) {
            flushWaveSegment();
        }
    }
}

void LiveRunner::onDrawSceneTick(int64_t nowNs) {
    (void)nowNs;
    if (m_state != LiveRunState::Running) return;
    auto* pl = PlayLayer::get();
    const bool inActivePlay = pl && !pl->m_isPaused && !pl->m_hasCompletedLevel;
    if (!inActivePlay) {
        finalize();
    }
}

void LiveRunner::finalize() {
    if (m_state != LiveRunState::Running) return;

    flushWaveSegment();
    pauseSyncSegment();
    m_capturingTrail.store(false, std::memory_order_release);

    auto& bridge = bmi::platform::TouchBridge::get();
    bridge.stopLiveTapCapture();

    std::vector<bmi::platform::RawTouchSample> tapSamples;
    bridge.fetchLiveTapSamples(tapSamples);

    std::vector<TraceEvent> events;
    std::vector<TraceFrame> frames;
    TraceCollector::get().stopInternal(events, frames);

    auto  endSync = bmi::sync::FramePacer::get().snapshot();
    auto& cfg     = bmi::core::Config::get();

    LiveTestResult res{};
    res.activeDurationSec = elapsedSec();
    res.attemptsCount     = m_attemptsCount;
    res.cbfModEnabled     = cfg.cbfEnabled.load(std::memory_order_relaxed);
    res.cbfWasActive      = res.cbfModEnabled && cfg.precisionFix.load(std::memory_order_relaxed);

    res.hwHz              = endSync.hwHz;
    res.latchMissDelta    = m_accLatchMiss;
    res.overrunDelta      = m_accOverruns;
    res.drainDelta        = m_accDrains;
    res.a2pMs             = endSync.a2pMs;
    res.l2pMs             = endSync.l2pMs;
    res.anchorWasLocked   = m_sawAnchorLock || endSync.anchorActive;

    std::vector<double> dts = m_frameDts;
    res.frameCount = static_cast<int>(dts.size());
    if (!dts.empty()) {
        double dtSum = 0.0;
        for (double d : dts) dtSum += d;
        double avgDt = dtSum / static_cast<double>(dts.size());
        res.avgFps = (avgDt > 0.0) ? (1000.0 / avgDt) : 0.0;

        double minWinFps = res.avgFps;
        double winMs = 0.0;
        size_t j = 0;
        for (size_t i = 0; i < dts.size(); ++i) {
            winMs += dts[i];
            while (j < i && (winMs - dts[j]) >= 250.0) {
                winMs -= dts[j];
                j++;
            }
            if (winMs >= 250.0) {
                double fpsW = static_cast<double>(i - j + 1) * 1000.0 / winMs;
                if (fpsW < minWinFps) minWinFps = fpsW;
            }
        }
        res.minFps = minWinFps;

        std::sort(dts.begin(), dts.end());
        res.dtP95Ms = percentile(dts, 0.95);
        res.dtMaxMs = dts.back();

        size_t lowCnt = std::max<size_t>(1, static_cast<size_t>(std::llround(static_cast<double>(dts.size()) * 0.01)));
        double lowSum = 0.0;
        for (size_t k = dts.size() - lowCnt; k < dts.size(); ++k) lowSum += dts[k];
        double lowAvgDt = lowSum / static_cast<double>(lowCnt);
        res.low1Fps = (lowAvgDt > 0.0) ? (1000.0 / lowAvgDt) : 0.0;
    }

    const bool limitOn   = cfg.enableFpsLimit.load(std::memory_order_relaxed);
    const int  cfgTarget = static_cast<int>(cfg.targetFps.load(std::memory_order_relaxed));
    res.targetFpsRef     = (limitOn && cfgTarget > 0) ? cfgTarget : res.hwHz;

    const double frameDenom = static_cast<double>(std::max(1, res.frameCount));
    res.overrunPct          = 100.0 * static_cast<double>(res.overrunDelta) / frameDenom;
    res.latchMissPct        = 100.0 * static_cast<double>(res.latchMissDelta) / frameDenom;
    res.fpsRatioPct         = (res.targetFpsRef > 0 && res.avgFps > 0.0)
                                ? (100.0 * res.avgFps / static_cast<double>(res.targetFpsRef))
                                : 100.0;

    if (m_workSamplesMs.size() >= 20) {
        std::sort(m_workSamplesMs.begin(), m_workSamplesMs.end());
        res.workSampleCount = static_cast<int>(m_workSamplesMs.size());
        res.workP50Ms       = percentile(m_workSamplesMs, 0.50);
        res.workP95Ms       = percentile(m_workSamplesMs, 0.95);
        res.workP99Ms       = percentile(m_workSamplesMs, 0.99);

        if (res.anchorWasLocked && res.hwHz > 0) {
            const double periodMs = 1000.0 / static_cast<double>(res.hwHz);
            double rawRec = (res.workP99Ms - res.workP50Ms) + 0.45;
            if (res.latchMissDelta > 0) {
                rawRec += (res.latchMissPct > 1.0) ? 0.50 : 0.35;
            }
            rawRec = std::clamp(rawRec, 0.60, std::max(0.60, periodMs * 0.65));
            double rounded = std::ceil(rawRec * 20.0) / 20.0;
            res.recommendedMarginMs = bmi::limits::clampVsyncMarginMs(rounded);
            res.hasMarginRec        = true;
        }
    }

    std::vector<double> k2ui;
    k2ui.reserve(tapSamples.size());
    for (auto const& s : tapSamples) {
        if (s.recvNs >= s.eventNs) {
            double dMs = static_cast<double>(s.recvNs - s.eventNs) / 1e6;
            if (dMs >= 0.0 && dMs <= 60.0) k2ui.push_back(dMs);
        }
    }
    if (!k2ui.empty()) {
        std::sort(k2ui.begin(), k2ui.end());
        res.hwTouchEvents   = static_cast<int>(k2ui.size());
        res.kernelToUiP50Ms = percentile(k2ui, 0.50);
        res.kernelToUiP95Ms = percentile(k2ui, 0.95);
        res.kernelToUiMaxMs = k2ui.back();
    }

    res.buttonEvents  = m_buttonEvents;
    res.zeroTsEvents  = m_zeroTsEvents;
    res.subMsTsEvents = m_subMsTsEvents;
    if (res.buttonEvents == 0) {
        res.timestampKind = LiveTimestampKind::None;
    } else if (res.zeroTsEvents * 2 >= res.buttonEvents) {
        res.timestampKind = LiveTimestampKind::MissingZero;
    } else if (res.subMsTsEvents > 0) {
        res.timestampKind = LiveTimestampKind::Nanoseconds;
    } else {
        res.timestampKind = LiveTimestampKind::Milliseconds;
    }

    if (!m_kernelToGlMs.empty()) {
        std::sort(m_kernelToGlMs.begin(), m_kernelToGlMs.end());
        res.kernelToGlP50Ms = percentile(m_kernelToGlMs, 0.50);
        res.kernelToGlP95Ms = percentile(m_kernelToGlMs, 0.95);
    }

    res.executedEvents = static_cast<int>(events.size());
    std::vector<double> evToExec;
    evToExec.reserve(events.size());
    for (auto const& e : events) {
        if (e.clamped) res.clampedEvents++;
        double e2e = (e.tExec - e.tEv) * 1000.0;
        if (e2e >= 0.0 && e2e < 200.0) evToExec.push_back(e2e);
    }
    if (!events.empty()) {
        res.clampedPct = 100.0 * static_cast<double>(res.clampedEvents) / static_cast<double>(events.size());
    }
    if (!evToExec.empty()) {
        std::sort(evToExec.begin(), evToExec.end());
        res.evToExecP50Ms = percentile(evToExec, 0.50);
        res.evToExecP95Ms = percentile(evToExec, 0.95);
    }
    double execRefP50 = (res.evToExecP50Ms > 0.0) ? res.evToExecP50Ms : res.kernelToGlP50Ms;
    if (execRefP50 > 0.0 && res.a2pMs > 0.0) {
        res.estTotalP50Ms = execRefP50 + res.a2pMs;
    }

    for (auto const& f : frames) {
        if (f.resync) res.resyncCount++;
        double absErr = std::abs(f.phaseErrMs);
        if (absErr > res.phaseErrMaxMs) res.phaseErrMaxMs = absErr;
    }

    if (m_waveClickAbsErrMs.size() >= 4) {
        std::sort(m_waveClickAbsErrMs.begin(), m_waveClickAbsErrMs.end());
        res.hasLiveWaveError  = true;
        res.liveWaveClicks    = static_cast<int>(m_waveClickAbsErrMs.size());
        res.liveClickErrP50Ms = percentile(m_waveClickAbsErrMs, 0.50);
        res.liveClickErrP95Ms = percentile(m_waveClickAbsErrMs, 0.95);
        res.liveClickErrMaxMs = m_waveClickAbsErrMs.back();
    }

    const double periodMs = (res.targetFpsRef > 0) ? (1000.0 / static_cast<double>(res.targetFpsRef)) : 0.0;
    const bool   droppedFrame = (periodMs > 0.0) && (res.dtMaxMs > periodMs * 1.75);
    res.syncDriftSeen = m_syncDriftSeen ||
                        (res.anchorWasLocked && periodMs > 0.0 && endSync.waitMs > periodMs * 0.85);

    if (res.frameCount < 15) {
        res.framesVerdict = ProbeVerdict::Yellow;
        res.framesReason  = "Too few frames recorded";
    } else {
        const bool fpsPerfect = (res.targetFpsRef <= 0) || (res.fpsRatioPct >= 99.0);
        const bool fpsGood    = (res.targetFpsRef <= 0) || (res.fpsRatioPct >= 96.5);
        const bool fpsWarn    = (res.targetFpsRef <= 0) || (res.fpsRatioPct >= 85.0);
        const bool fPerf = fpsPerfect && (res.overrunDelta == 0) && (res.latchMissDelta == 0) &&
                           (res.drainDelta == 0) && !res.syncDriftSeen && !droppedFrame;
        const bool fGood = fpsGood && (res.overrunPct <= 1.0) && (res.latchMissPct <= 1.0) &&
                           !res.syncDriftSeen && (res.drainDelta <= 1);
        const bool fWarn = fpsWarn && (res.overrunPct <= 25.0) && (res.latchMissPct <= 5.0);
        if (fPerf) {
            res.framesVerdict = ProbeVerdict::Perfect;
            res.framesReason  = "Flawless frame pacing";
        } else if (fGood) {
            res.framesVerdict = ProbeVerdict::Green;
            res.framesReason  = "Stable frame pacing";
        } else {
            res.framesVerdict = fWarn ? ProbeVerdict::Yellow : ProbeVerdict::Red;
            std::vector<std::string> r;
            if (res.syncDriftSeen)      r.push_back("sync drift detected");
            if (res.drainDelta > 1)     r.push_back(fmt::format("queue drains {}", res.drainDelta));
            if (res.targetFpsRef > 0 && res.fpsRatioPct < 96.5) {
                r.push_back(fmt::format("avg {:.1f}/{} FPS ({:.0f}%)", res.avgFps, res.targetFpsRef, res.fpsRatioPct));
            }
            if (res.overrunPct > 1.0)   r.push_back(fmt::format("overruns {:.1f}%", res.overrunPct));
            if (res.latchMissPct > 1.0) r.push_back(fmt::format("VSync miss {:.1f}%", res.latchMissPct));
            if (r.empty() && droppedFrame) r.push_back(fmt::format("frame spike {:.1f} ms", res.dtMaxMs));
            res.framesReason = r.empty() ? std::string("Frame variance") : joinParts(r);
        }
    }

    if (res.buttonEvents == 0 && res.hwTouchEvents == 0) {
        res.inputVerdict = ProbeVerdict::Green;
        res.inputReason  = "No clicks recorded";
    } else if (res.timestampKind == LiveTimestampKind::MissingZero) {
        res.inputVerdict = ProbeVerdict::Yellow;
        res.inputReason  = "Inputs arrived without timestamps";
    } else {
        const bool clkPerf = !res.cbfWasActive || (res.clampedEvents == 0 && res.resyncCount == 0);
        const bool clkGood = !res.cbfWasActive || (res.clampedPct <= 1.0 && res.resyncCount == 0);
        const bool clkWarn = !res.cbfWasActive || (res.clampedPct <= 5.0 && res.resyncCount <= 2);
        const bool wavPerf = !res.hasLiveWaveError || res.liveClickErrP95Ms <= 0.25;
        const bool wavGood = !res.hasLiveWaveError || res.liveClickErrP95Ms <= 0.80;
        const bool wavWarn = !res.hasLiveWaveError || res.liveClickErrP95Ms <= 4.50;

        if (clkPerf && wavPerf) {
            res.inputVerdict = ProbeVerdict::Perfect;
            res.inputReason  = res.hasLiveWaveError ? "Exact live click precision" : "Zero-loss live input";
        } else if (clkGood && wavGood) {
            res.inputVerdict = ProbeVerdict::Green;
            res.inputReason  = "Clean live input";
        } else {
            res.inputVerdict = (clkWarn && wavWarn) ? ProbeVerdict::Yellow : ProbeVerdict::Red;
            std::vector<std::string> r;
            if (res.cbfWasActive && res.clampedPct > 1.0) {
                r.push_back(fmt::format("clamped {:.1f}%", res.clampedPct));
            }
            if (res.cbfWasActive && res.resyncCount > 0) {
                r.push_back(fmt::format("resyncs={}", res.resyncCount));
            }
            if (res.hasLiveWaveError && res.liveClickErrP95Ms > 0.80) {
                r.push_back(fmt::format("wave err p95={:.2f}ms", res.liveClickErrP95Ms));
            }
            res.inputReason = r.empty() ? std::string("Input delivery variance") : joinParts(r);
        }
    }

    res.verdict = (verdictRank(res.inputVerdict) >= verdictRank(res.framesVerdict))
                    ? res.inputVerdict : res.framesVerdict;
    res.valid   = (res.frameCount >= 5);

    m_frameDts.clear();
    m_workSamplesMs.clear();
    m_kernelToGlMs.clear();
    m_waveClickAbsErrMs.clear();

    m_lastResult = res;
    m_state      = LiveRunState::Finished;
    m_resultRev++;

    if (res.valid) {
        bmi::ui::showBmiToast(bmi::ui::tr(bmi::ui::StrKey::NotifLiveFinished), NotificationIcon::Success, 3.0f);
    }

    log::info(
        "\n=== BMI Diagnostic Test Result: Live Gameplay ===\n"
        "  Duration        : {:.1f}s (until pause, attempts={})\n"
        "  Frames Status   : {} ({})\n"
        "  Input Status    : {} ({})\n"
        "  Framerate (FPS) : avg={:.1f} | min={:.1f} | 1%low={:.1f} (tgt {} FPS, {:.1f}%, dt95={:.2f}ms, max={:.2f}ms, n={})\n"
        "  VSync & Work    : Work p50={:.2f}ms p95={:.2f}ms p99={:.2f}ms (n={}) | LatchMiss={} ({:.2f}%) | Overruns={} ({:.2f}%) | Drains={} | RecMargin={:.2f}ms ({})\n"
        "  Live Input      : buttons={} [ts={}] | Kernel->UI p50={:.2f}/p95={:.2f}ms (n={}) | Kernel->Exec p50={:.2f}/p95={:.2f}ms | Clamped={} ({:.1f}%) | Resyncs={}\n"
        "  Live Wave Err   : {} (n={}: p50={:.2f}ms p95={:.2f}ms max={:.2f}ms)",
        res.activeDurationSec, res.attemptsCount,
        shortVerdictStr(res.framesVerdict), res.framesReason,
        shortVerdictStr(res.inputVerdict), res.inputReason,
        res.avgFps, res.minFps, res.low1Fps, res.targetFpsRef, res.fpsRatioPct, res.dtP95Ms, res.dtMaxMs, res.frameCount,
        res.workP50Ms, res.workP95Ms, res.workP99Ms, res.workSampleCount,
        res.latchMissDelta, res.latchMissPct, res.overrunDelta, res.overrunPct, res.drainDelta,
        res.recommendedMarginMs, res.hasMarginRec ? "valid" : "n/a",
        res.buttonEvents, liveTimestampKindName(res.timestampKind),
        res.kernelToUiP50Ms, res.kernelToUiP95Ms, res.hwTouchEvents,
        res.evToExecP50Ms, res.evToExecP95Ms,
        res.clampedEvents, res.clampedPct, res.resyncCount,
        res.hasLiveWaveError ? "OK" : "N/A", res.liveWaveClicks,
        res.liveClickErrP50Ms, res.liveClickErrP95Ms, res.liveClickErrMaxMs
    );
}

} // namespace bmi::bench
