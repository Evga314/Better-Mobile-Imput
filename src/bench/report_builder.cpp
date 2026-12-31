#include "report_builder.hpp"
#include "sensor_probe.hpp"
#include "live_runner.hpp"
#include "wave_runner.hpp"
#include "../core/config.hpp"
#include "../core/status.hpp"
#include "../physics/custom_tps.hpp"
#include "../platform/android/touch_bridge.hpp"
#include "../sync/frame_pacer.hpp"
#include <Geode/Geode.hpp>
#include <Geode/utils/file.hpp>
#if __has_include(<Geode/utils/async.hpp>)
#include <Geode/utils/async.hpp>
#define BMI_HAS_GEODE_ASYNC 1
#else
#define BMI_HAS_GEODE_ASYNC 0
#endif
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif

namespace bmi::bench {

namespace {

std::string getSysProp(const char* key) {
#ifdef __ANDROID__
    char buf[PROP_VALUE_MAX] = {};
    if (__system_property_get(key, buf) > 0) return std::string(buf);
#endif
    return "unknown";
}

const char* verdictStr(ProbeVerdict v) {
    switch (v) {
        case ProbeVerdict::None:    return "N/A";
        case ProbeVerdict::Perfect: return "PERFECT";
        case ProbeVerdict::Green:   return "PASS (GOOD)";
        case ProbeVerdict::Yellow:  return "WARN (MODERATE)";
        case ProbeVerdict::Red:     return "ISSUE";
    }
    return "N/A";
}

template <typename StrT>
std::string geodeStrToStd(const StrT& s) {
    if constexpr (std::is_same_v<std::decay_t<StrT>, std::string>) {
        return s;
    } else if constexpr (std::is_convertible_v<StrT, std::string_view>) {
        return std::string(std::string_view(s));
    } else if constexpr (requires { s.c_str(); }) {
        return std::string(s.c_str());
    } else {
        return std::string(s);
    }
}

std::string toLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

bool matchMethodToken(std::string_view low, std::string_view token) {
    size_t pos = low.find(token);
    while (pos != std::string_view::npos) {
        size_t after = pos + token.size();
        bool endOk = (after >= low.size()) ||
                     (!std::isalnum(static_cast<unsigned char>(low[after])) && low[after] != '_');
        if (endOk) return true;
        pos = low.find(token, pos + 1);
    }
    return false;
}

const char* classifySensitiveHook(std::string_view hookName) {
    if (hookName.empty()) return nullptr;
    std::string low = toLowerAscii(hookName);

    // Physics / TPS / Step loop (strict method-name boundaries to avoid updateCamera/updateVisibility noise)
    if (matchMethodToken(low, "getmodifieddelta") ||
        matchMethodToken(low, "calculatesteps") ||
        matchMethodToken(low, "processcommands") ||
        matchMethodToken(low, "gjbasegamelayer::update") ||
        matchMethodToken(low, "playlayer::postupdate") ||
        matchMethodToken(low, "playlayer::resetlevel") ||
        matchMethodToken(low, "playlayer::update") ||
        matchMethodToken(low, "playerobject::update")) {
        return "Physics/TPS";
    }
    // Speedhack / Scheduler / Delta time
    if (matchMethodToken(low, "ccscheduler::update") ||
        matchMethodToken(low, "ccscheduler::settimescale") ||
        matchMethodToken(low, "ccdirector::calculatedeltatime") ||
        matchMethodToken(low, "updatetimewarp") ||
        matchMethodToken(low, "applytimewarp")) {
        return "Speedhack/Clock";
    }
    // Input / Touch / Button queue
    if (matchMethodToken(low, "handlebutton") ||
        matchMethodToken(low, "queuebutton") ||
        matchMethodToken(low, "processqueuedbuttons") ||
        matchMethodToken(low, "cctouchdispatcher::touches") ||
        matchMethodToken(low, "cctouchdispatcher::touchesbegan") ||
        matchMethodToken(low, "cctouchdispatcher::touchesended") ||
        matchMethodToken(low, "cceglview::handletouchesbegin") ||
        matchMethodToken(low, "cceglview::handletouchesend") ||
        matchMethodToken(low, "cckeyboarddispatcher::dispatchkeyboardmsg")) {
        return "Input/Touch";
    }
    // Render / VSync / Frame Pacing
    if (matchMethodToken(low, "ccdirector::drawscene") ||
        matchMethodToken(low, "ccdirector::mainloop") ||
        matchMethodToken(low, "swapbuffers") ||
        matchMethodToken(low, "eglswapinterval") ||
        matchMethodToken(low, "updatefps") ||
        matchMethodToken(low, "setanimationinterval")) {
        return "Render/VSync";
    }
    // Triggers / Spawn sync
    if (matchMethodToken(low, "updatespawntriggers") ||
        matchMethodToken(low, "spawngroup")) {
        return "Triggers";
    }
    return nullptr;
}

template <typename HookPtr>
uintptr_t readHookAddress(const HookPtr& h) {
    if constexpr (requires { h->getAddress(); }) {
        return static_cast<uintptr_t>(h->getAddress());
    } else {
        return 0;
    }
}

template <typename HookPtr>
std::string readHookName(const HookPtr& h) {
    if constexpr (requires { h->getDisplayName(); }) {
        return geodeStrToStd(h->getDisplayName());
    } else {
        return "";
    }
}

template <typename HookPtr>
bool readHookEnabled(const HookPtr& h) {
    if constexpr (requires { h->isEnabled(); }) {
        return static_cast<bool>(h->isEnabled());
    } else {
        return true;
    }
}

template <typename HookPtr>
int readHookPriority(const HookPtr& h) {
    if constexpr (requires { h->getPriority(); }) {
        return static_cast<int>(h->getPriority());
    } else {
        return 0;
    }
}

template <typename ModPtr>
size_t readPatchCount(const ModPtr& m) {
    if constexpr (requires { m->getPatches(); }) {
        return m->getPatches().size();
    } else {
        return 0;
    }
}

void appendInstalledModsSection(std::ostringstream& out, bool addLeadingNewline) {
    auto* loader = geode::Loader::get();
    auto* self   = geode::Mod::get();
    if (!loader || !self) return;

    struct BmiHookInfo {
        std::string name;
        int         priority = 0;
    };

    std::unordered_map<uintptr_t, BmiHookInfo>   bmiByAddr;
    std::unordered_map<std::string, BmiHookInfo> bmiByName;
    if constexpr (requires { self->getHooks(); }) {
        for (auto const& h : self->getHooks()) {
            if (!h || !readHookEnabled(h)) continue;
            uintptr_t   addr = readHookAddress(h);
            std::string name = readHookName(h);
            int         prio = readHookPriority(h);
            if (addr != 0) {
                bmiByAddr[addr] = BmiHookInfo{name, prio};
            }
            if (!name.empty()) {
                bmiByName[toLowerAscii(name)] = BmiHookInfo{name, prio};
            }
        }
    }

    auto mods = loader->getAllMods();
    std::sort(mods.begin(), mods.end(), [](auto const& a, auto const& b) {
        if (!a || !b) return a < b;
        return geodeStrToStd(a->getID()) < geodeStrToStd(b->getID());
    });

    struct OverlapLine {
        std::string modLabel;
        std::string detail;
        bool        exact = false;
    };

    std::vector<std::string> loadedLines;
    std::vector<std::string> inactiveLines;
    std::vector<OverlapLine> overlaps;

    for (auto const& m : mods) {
        if (!m) continue;
        std::string id  = geodeStrToStd(m->getID());
        std::string ver = m->getVersion().toVString();
        bool isSelf     = (m == self);
        bool isLoaded   = m->isLoaded();

        size_t activeHooks = 0;
        size_t totalHooks  = 0;
        size_t patchCount  = readPatchCount(m);

        if (isLoaded) {
            if constexpr (requires { m->getHooks(); }) {
                auto hooks = m->getHooks();
                totalHooks = hooks.size();
                std::unordered_set<std::string> seenForMod;

                for (auto const& h : hooks) {
                    if (!h) continue;
                    bool en = readHookEnabled(h);
                    if (en) activeHooks++;
                    if (isSelf || !en) continue;

                    uintptr_t   addr = readHookAddress(h);
                    std::string name = readHookName(h);
                    int         prio = readHookPriority(h);
                    std::string low  = toLowerAscii(name);

                    const BmiHookInfo* bmiMatch = nullptr;
                    if (addr != 0) {
                        auto it = bmiByAddr.find(addr);
                        if (it != bmiByAddr.end()) bmiMatch = &it->second;
                    }
                    if (!bmiMatch && !low.empty()) {
                        auto it = bmiByName.find(low);
                        if (it != bmiByName.end()) bmiMatch = &it->second;
                    }

                    if (bmiMatch) {
                        const char* order = (prio < bmiMatch->priority)
                            ? "BEFORE BMI"
                            : ((prio > bmiMatch->priority) ? "AFTER BMI" : "SAME prio");
                        std::string dispName = !bmiMatch->name.empty() ? bmiMatch->name : name;
                        std::string dedupKey = "E|" + dispName + "|" + std::to_string(prio);
                        if (seenForMod.insert(dedupKey).second) {
                            std::ostringstream d;
                            d << "[EXACT] " << dispName
                              << " (prio=" << prio << " vs BMI=" << bmiMatch->priority
                              << ", " << order << ")";
                            overlaps.push_back(OverlapLine{id + " " + ver, d.str(), true});
                        }
                    } else if (const char* cat = classifySensitiveHook(name)) {
                        std::string dedupKey = "R|" + name + "|" + std::to_string(prio);
                        if (seenForMod.insert(dedupKey).second) {
                            std::ostringstream d;
                            d << "[" << cat << "] " << name << " (prio=" << prio << ")";
                            overlaps.push_back(OverlapLine{id + " " + ver, d.str(), false});
                        }
                    }
                }
            }

            std::ostringstream line;
            line << "  - " << id << " " << ver;
            if (isSelf) line << " [self]";
            line << " (hooks=" << activeHooks;
            if (totalHooks != activeHooks) line << "/" << totalHooks;
            if (patchCount > 0) line << ", patches=" << patchCount;
            line << ")";
            loadedLines.push_back(line.str());
        } else {
            inactiveLines.push_back(id + " " + ver);
        }
    }

    if (addLeadingNewline) {
        out << "\n";
    }
    out << "[Installed Mods & Hook Overlaps]\n";
    out << "  Mods Summary : Loaded=" << loadedLines.size()
        << " | Disabled/Unloaded=" << inactiveLines.size()
        << " | BMI Active Hooks=" << bmiByAddr.size() << "\n";

    out << "  Loaded Mods  :\n";
    for (auto const& l : loadedLines) {
        out << l << "\n";
    }
    if (!inactiveLines.empty()) {
        out << "  Disabled/Unloaded (" << inactiveLines.size() << "): ";
        for (size_t i = 0; i < inactiveLines.size(); ++i) {
            if (i > 0) out << ", ";
            out << inactiveLines[i];
        }
        out << "\n";
    }

    // Sort overlaps: exact overlaps first, then by mod name
    std::stable_sort(overlaps.begin(), overlaps.end(), [](const OverlapLine& a, const OverlapLine& b) {
        if (a.exact != b.exact) return a.exact > b.exact;
        return a.modLabel < b.modLabel;
    });

    out << "  Hook Overlaps & Engine Interference (" << overlaps.size() << "):\n";
    if (overlaps.empty()) {
        out << "    None detected among other loaded Geode mods.\n";
    } else {
        for (auto const& ov : overlaps) {
            out << "    - " << ov.modLabel << " -> " << ov.detail << "\n";
        }
    }
}

} // namespace

DeviceInfo collectDeviceInfo() {
    DeviceInfo info{};
    info.manufacturer   = getSysProp("ro.product.manufacturer");
    info.model          = getSysProp("ro.product.model");
    info.androidRelease = getSysProp("ro.build.version.release");
    info.socPlatform    = getSysProp("ro.board.platform");
    info.apiLevel       = bmi::core::StatusRegistry::get().apiLevel();
    return info;
}

std::string buildFullReportText() {
    auto  dev    = collectDeviceInfo();
    auto& cfg    = bmi::core::Config::get();
    auto& status = bmi::core::StatusRegistry::get();
    auto  sync   = bmi::sync::FramePacer::get().snapshot();
    auto& probe  = SensorProbe::get();
    auto& wave   = WaveRunner::get();

    std::ostringstream out;
    out << std::fixed << std::setprecision(2);
    out << "========================================\n";
    out << " Better Mobile Input - Diagnostic Report\n";
    out << "========================================\n";
    out << "Mod Version : " << geode::Mod::get()->getVersion().toVString()
        << " (Geode " << geode::Loader::get()->getVersion().toVString() << ")\n";
    out << "Device      : " << dev.manufacturer << " " << dev.model << "\n";
    out << "Android     : " << dev.androidRelease << " (API " << dev.apiLevel << ")\n";
    out << "SoC         : " << dev.socPlatform << "\n\n";

    out << "[Active Settings]\n";
    out << "  Unbuffered Touch  : " << (cfg.unbufferedInput.load() ? "ON" : "OFF") << "\n";
    out << "  Filter ACTION_MOVE: " << (cfg.filterMove.load() ? "ON" : "OFF") << "\n";
    out << "  Disable VSync     : " << (cfg.disableVsync.load() ? "ON" : "OFF") << "\n";
    out << "  Post-Swap Limiter : " << (cfg.enableFpsLimit.load() ? "ON" : "OFF")
        << " (Target FPS=" << cfg.targetFps.load() << ")\n";
    out << "  VSync Anchor      : " << (cfg.vsyncAnchor.load() ? "ON" : "OFF")
        << " (Margin=" << cfg.vsyncMarginMs.load() << " ms)\n";
    out << "  ADPF Hint         : " << (cfg.adpfHint.load() ? "ON" : "OFF") << "\n";
    out << "  CBF Enabled       : " << (cfg.cbfEnabled.load() ? "ON" : "OFF")
        << " (CoS=" << (cfg.clickOnSteps.load() ? "ON" : "OFF")
        << ", SafeMode=" << (cfg.safeMode.load() ? "ON" : "OFF") << ")\n";
    out << "  Precision Fix     : " << (cfg.precisionFix.load() ? "ON" : "OFF")
        << " (Input Window=" << cfg.inputWindowMs.load() << " ms)\n";
    {
        double manTps = cfg.customTpsValue.load();
        double detTps = bmi::physics::CustomTpsTracker::get().detectedTps();
        out << "  Custom TPS Support: " << (cfg.customTpsSupport.load() ? "ON" : "OFF") << " (";
        if (manTps >= bmi::limits::kCustomTpsMinNonZero) {
            out << "Manual=" << manTps << " TPS, Detected=" << detTps << " TPS";
        } else {
            out << "Auto, Detected=" << detTps << " TPS";
        }
        out << ")\n";
    }
    out << "  Mid-Step Spawns   : " << (cfg.midStepSpawnSync.load() ? "ON" : "OFF") << "\n";
    out << "  Notifications     : Drift=" << (cfg.notifyDesync.load() ? "ON" : "OFF")
        << ", SimResync=" << (cfg.notifySimResync.load() ? "ON" : "OFF")
        << ", TpsMismatch=" << (cfg.notifyTpsMismatch.load() ? "ON" : "OFF")
        << ", Fallback=" << (cfg.notifyFallback.load() ? "ON" : "OFF") << "\n\n";

    out << "[Subsystems (Capability | Runtime State)]\n";
    out << status.formatSummary() << "\n";

    out << "[Display & Sync Snapshot]\n";
    out << "  Display Refresh : " << sync.hwHz << " Hz ("
        << (sync.eglHzSource ? "EGL Compositor" : "Display API")
        << ", Anchor=" << (sync.anchorActive ? "LOCKED" : "INACTIVE") << ")\n";
    out << "  acquire2present : " << sync.a2pMs << " ms | latch2present: " << sync.l2pMs << " ms\n";
    out << "  Queue Wait EMA  : " << sync.waitMs << " ms | Work EMA: " << sync.workMs << " ms\n";
    out << "  Last Phase Err  : " << sync.phaseErrMs << " ms\n";
    out << "  Session Totals  : LatchMiss=" << sync.latchMissCnt
        << " Overruns=" << sync.overrunCnt
        << " QueueDrains=" << sync.drainCnt << "\n\n";

    if (probe.hasResult()) {
        auto const& p = probe.lastResult();
        out << "[Touch Sensor Probe (5s Finger Test)]\n";
        out << "  Verdict         : " << verdictStr(p.verdict) << "\n";
        out << "  Timestamp Res   : " << (p.usesNanos ? "Nanoseconds (API 34+)" : "Milliseconds (1ms step)") << "\n";
        out << "  Samples/Packets : " << p.totalSamples << " / " << p.packetCount
            << " (Batch Ratio=" << p.batchRatio << "x)\n";
        out << "  Polling Rate    : median " << p.pollingMedianHz << " Hz (p95 " << p.pollingP95Hz << " Hz)\n";
        out << "  Kernel -> Game  : p50=" << p.deliveryP50Ms << " ms | p95=" << p.deliveryP95Ms
            << " ms | max=" << p.deliveryMaxMs << " ms\n";
        out << "  Suggested Window: " << p.recommendedWindowMs << " ms\n";
        out << "  Note            : " << p.summary << "\n\n";
    }

    if (wave.hasResult()) {
        auto const& w = wave.lastResult();
        out << "[Synthetic Wave Engine Test ("
            << (w.deliveryMode == WaveDeliveryMode::UIThread ? "UI Thread Pipeline" : "Virtual Kernel")
            << ")]\n";
        out << "  Player Mode     : " << wavePlayerModeName(w.playerMode) << "\n";
        if (w.playerMode == WavePlayerMode::TwoPlayer && w.p1.hasClickTiming && w.p2.hasClickTiming) {
            out << "  P1 / P2 Error   : P1 p95=" << std::setprecision(2) << w.p1.clickErrP95Ms
                << "ms max=" << w.p1.clickErrMaxMs << "ms wob=" << std::setprecision(3) << w.p1.waveWobbleBlocks
                << "bl | P2 p95=" << std::setprecision(2) << w.p2.clickErrP95Ms
                << "ms max=" << w.p2.clickErrMaxMs << "ms wob=" << std::setprecision(3) << w.p2.waveWobbleBlocks << "bl\n";
        }
        out << "  Input Status    : " << verdictStr(w.inputVerdict)
            << " (" << w.inputReason << ")\n";
        out << "  Frames Status   : " << verdictStr(w.framesVerdict)
            << " (" << w.framesReason << ")\n";
        out << "  Preset          : " << wavePresetName(w.preset)
            << " [hold=" << formatWaveDurationMs(w.holdMs, w.usesNanos)
            << "ms, rel=" << formatWaveDurationMs(w.releaseMs, w.usesNanos)
            << "ms, cycles=" << w.plannedCycles << "]\n";
        out << "  Injection Mode  : " << waveDeliveryModeName(w.deliveryMode)
            << " | Timestamp Res=" << (w.usesNanos ? "ns (API 34+)" : "1ms");
        out << "\n";
        if (w.hasClickTiming) {
            out << "  Click Timing Error (Click Error): p50=" << std::setprecision(2) << w.clickErrP50Ms
                << " ms | p95=" << w.clickErrP95Ms << " ms | max=" << w.clickErrMaxMs
                << " ms (n=" << w.trimmedClicks << " trimmed clicks)\n";
            out << "  Hold / Release (UP / DN p95)    : UP=" << std::setprecision(2) << w.holdErrP95Ms
                << " ms (avg " << w.holdAvgMs << ") | DN=" << w.releaseErrP95Ms
                << " ms (avg " << w.releaseAvgMs << ") | Bias="
                << std::showpos << w.biasMs << std::noshowpos << " ms\n";
        }
        if (w.hasWaveGeometry) {
            out << "  Wave Wobble (Wobble)            : " << std::setprecision(3) << w.waveWobbleBlocks << " blocks\n";
            if (w.hasDriftBlocks) {
                out << "  Wave Drift (Drift)              : " << std::showpos << std::setprecision(3) << w.waveDriftBlocks
                    << std::noshowpos << " blocks (per " << w.driftRefClicks << " clicks)\n";
            } else if (!w.isSymmetricPreset) {
                out << "  Wave Drift (Drift)              : N/A (asymmetric hold/release)\n";
            }
        }
        if (w.speedOrTwChanged || w.sizeChanged || w.touchedBoundary || w.notWaveMode) {
            out << "  Track Flags                     :"
                << (w.speedOrTwChanged ? " [Speed/Timewarp changed]" : "")
                << (w.sizeChanged      ? " [Wave size changed]"      : "")
                << (w.touchedBoundary  ? " [Floor/Ceiling touched]"  : "")
                << (w.notWaveMode      ? " [Not wave mode]"          : "") << "\n";
        }
        out << "  Framerate (FPS)                 : avg " << std::setprecision(2) << w.avgFps
            << " | min(0.25s) " << std::setprecision(1) << w.minFps
            << " | 1% low " << w.low1Fps;
        if (w.targetFpsRef > 0) {
            out << " (target " << w.targetFpsRef << ", " << std::setprecision(1) << w.fpsRatioPct << "%)";
        }
        out << "\n";
        out << "  Frame Time (dt)                 : p95=" << std::setprecision(2) << w.dtP95Ms
            << " ms | max=" << w.dtMaxMs << " ms (frames=" << w.frameCount << ")\n";
        out << "  Sync Deltas (VSync / Overruns)  : LatchMiss=" << w.latchMissDelta
            << " (" << std::setprecision(2) << w.latchMissPct << "%)"
            << " | Overruns=" << w.overrunDelta
            << " (" << std::setprecision(2) << w.overrunPct << "%)"
            << " | Drains=" << w.drainDelta << "\n";
        out << "  Edges / Clamped (SimClock)      : inj=" << w.injectedEdges
            << " | exec=" << w.executedEvents
            << " | clamped=" << w.clampedEvents << " (" << std::setprecision(2) << w.clampedPct << "%)"
            << " | resyncs=" << w.resyncCount
            << " | max|phaseErr|=" << std::setprecision(3) << w.phaseErrMaxMs << " ms\n";
        if (w.cbfWasActive) {
            out << "  Queue Wait (Event -> Exec)      : p50=" << std::setprecision(2) << w.evToExecP50Ms
                << " ms | p95=" << w.evToExecP95Ms << " ms | max=" << w.evToExecMaxMs << " ms\n";
        }
    }

    auto& live = LiveRunner::get();
    if (live.hasResult()) {
        auto const& r = live.lastResult();
        out << "\n[Live Gameplay Test (Until Pause)]\n";
        out << "  Frames Status   : " << verdictStr(r.framesVerdict) << " (" << r.framesReason << ")\n";
        out << "  Input Status    : " << verdictStr(r.inputVerdict) << " (" << r.inputReason << ")\n";
        out << "  Active Duration : " << std::setprecision(1) << r.activeDurationSec
            << " s (attempts=" << r.attemptsCount << ")\n";
        out << "  Framerate (FPS) : avg " << std::setprecision(2) << r.avgFps
            << " | min(0.25s) " << std::setprecision(1) << r.minFps
            << " | 1% low " << r.low1Fps;
        if (r.targetFpsRef > 0) {
            out << " (target " << r.targetFpsRef << ", " << std::setprecision(1) << r.fpsRatioPct << "%)";
        }
        out << "\n";
        out << "  Frame Time (dt) : p95=" << std::setprecision(2) << r.dtP95Ms
            << " ms | max=" << r.dtMaxMs << " ms (frames=" << r.frameCount << ")\n";
        out << "  Sync & Work     : Work p50=" << r.workP50Ms << " / p95=" << r.workP95Ms
            << " / p99=" << r.workP99Ms << " ms (n=" << r.workSampleCount << ")"
            << " | LatchMiss=" << r.latchMissDelta << " (" << r.latchMissPct << "%)"
            << " | Overruns=" << r.overrunDelta << " (" << r.overrunPct << "%)"
            << " | Drains=" << r.drainDelta << "\n";
        if (r.hasMarginRec) {
            out << "  Suggested Margin: " << std::setprecision(2) << r.recommendedMarginMs << " ms\n";
        }
        out << "  Live Input      : buttons=" << r.buttonEvents
            << " | TimestampKind=" << liveTimestampKindName(r.timestampKind)
            << " | Kernel->UI p50=" << r.kernelToUiP50Ms << " / p95=" << r.kernelToUiP95Ms
            << " / max=" << r.kernelToUiMaxMs << " ms (n=" << r.hwTouchEvents << ")\n";
        out << "  Input Pipeline  : Kernel->GL p50=" << r.kernelToGlP50Ms << " / p95=" << r.kernelToGlP95Ms
            << " ms | Kernel->Exec p50=" << r.evToExecP50Ms << " / p95=" << r.evToExecP95Ms
            << " ms | Est Total (+a2p)=" << r.estTotalP50Ms << " ms\n";
        if (r.cbfWasActive) {
            out << "  SimClock Health : exec=" << r.executedEvents
                << " | clamped=" << r.clampedEvents << " (" << r.clampedPct << "%)"
                << " | resyncs=" << r.resyncCount
                << " | max|phaseErr|=" << std::setprecision(3) << r.phaseErrMaxMs << " ms\n";
        }
        if (r.hasLiveWaveError) {
            out << "  Live Wave Click : p50=" << std::setprecision(2) << r.liveClickErrP50Ms
                << " ms | p95=" << r.liveClickErrP95Ms
                << " ms | max=" << r.liveClickErrMaxMs << " ms (n=" << r.liveWaveClicks << " clicks)\n";
        }
    }

    appendInstalledModsSection(out, wave.hasResult() || live.hasResult());
    return out.str();
}

bool copyReportToClipboard() {
    return geode::utils::clipboard::write(buildFullReportText());
}

namespace {

std::string makeReportFilename() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    char fname[64];
    std::snprintf(fname, sizeof(fname), "bmi_report_%04d%02d%02d_%02d%02d%02d.txt",
        tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
        tm.tm_hour, tm.tm_min, tm.tm_sec);
    return std::string(fname);
}

template <typename PathT>
std::string pathToStdString(const PathT& path) {
    if constexpr (requires { path.string(); }) {
        return std::string(path.string());
    } else if constexpr (requires { path.native(); }) {
        return std::string(path.native());
    } else if constexpr (requires { path.str(); }) {
        return std::string(path.str());
    } else if constexpr (requires { path.c_str(); }) {
        return std::string(path.c_str());
    } else {
        return "";
    }
}

} // namespace

std::string saveReportToFile() {
    std::filesystem::path dir = std::filesystem::path(geode::Mod::get()->getConfigDir().string()) / "reports";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        geode::log::error("BMI Report: failed to create dir {}: {}", dir.string(), ec.message());
        return "";
    }

    auto fullPath = dir / makeReportFilename();
    auto writeRes = geode::utils::file::writeString(fullPath.string(), buildFullReportText());
    if (!writeRes) {
        geode::log::error("BMI Report: failed to write {}", fullPath.string());
        return "";
    }
    geode::log::info("BMI Report: saved to {}", fullPath.string());
    return fullPath.string();
}

bool shareReport() {
    return bmi::platform::TouchBridge::get().shareText(
        "Better Mobile Input - Diagnostic Report",
        buildFullReportText()
    );
}

void saveReportWithPicker(std::function<void(bool ok, bool cancelled, std::string pathOrErr)> onDone) {
    std::string reportText = buildFullReportText();
    std::string fileName   = makeReportFilename();

#if BMI_HAS_GEODE_ASYNC
    geode::utils::file::FilePickOptions opts{};
    opts.defaultPath.emplace(fileName);

    geode::async::spawn(
        geode::utils::file::pick(geode::utils::file::PickMode::SaveFile, opts),
        [reportText = std::move(reportText), onDone = std::move(onDone)](geode::utils::file::PickResult res) mutable {
            if (res.isOk()) {
                auto opt = std::move(res).unwrap();
                if (!opt.has_value()) {
                    geode::log::info("BMI Report: save cancelled by user (empty picker result)");
                    if (onDone) onDone(false, true, "");
                    return;
                }
                std::string chosenStr = pathToStdString(*opt);
                if (chosenStr.empty()) {
                    geode::log::info("BMI Report: save cancelled by user (empty path)");
                    if (onDone) onDone(false, true, "");
                    return;
                }
                auto wr = geode::utils::file::writeString(chosenStr, reportText);
                if (wr) {
                    geode::log::info("BMI Report: saved via system picker to {}", chosenStr);
                    if (onDone) onDone(true, false, chosenStr);
                } else {
                    geode::log::error("BMI Report: failed to write to picked path {}", chosenStr);
                    if (onDone) onDone(false, false, "");
                }
                return;
            }

            // On Android, dismissing/cancelling SAF SaveFile returns Err(...) (message may vary or be localized).
            // Never silently dump the report into Geode's internal folder when the picker did not return a file.
            std::string errStr = std::string(res.unwrapErr());
            geode::log::info("BMI Report: save picker dismissed/cancelled ({})", errStr);
            if (onDone) onDone(false, true, "");
        }
    );
    return;
#endif

    std::string fallback = saveReportToFile();
    if (onDone) onDone(!fallback.empty(), false, fallback);
}

} // namespace bmi::bench
