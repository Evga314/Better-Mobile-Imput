#include "report_builder.hpp"
#include "sensor_probe.hpp"
#include "wave_runner.hpp"
#include "../core/config.hpp"
#include "../core/status.hpp"
#include "../physics/custom_tps.hpp"
#include "../sync/frame_pacer.hpp"
#include <Geode/Geode.hpp>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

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
        case ProbeVerdict::Green:  return "PASS (GOOD)";
        case ProbeVerdict::Yellow: return "WARN (MODERATE)";
        case ProbeVerdict::Red:    return "ISSUE";
        default:                   return "N/A";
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
    out << "  Custom TPS Support: " << (cfg.customTpsSupport.load() ? "ON" : "OFF")
        << " (Detected=" << bmi::physics::CustomTpsTracker::get().detectedTps() << " TPS)\n";
    out << "  Mid-Step Spawns   : " << (cfg.midStepSpawnSync.load() ? "ON" : "OFF") << "\n\n";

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
        out << "[Synthetic Wave Engine Test]\n";
        out << "  Verdict         : " << verdictStr(w.verdict) << "\n";
        out << "  Preset          : " << wavePresetName(w.preset) << " (" << w.plannedCycles << " cycles)\n";
        out << "  Edges Injected  : " << w.injectedEdges << " | CBF Executed: " << w.executedEvents << "\n";
        out << "  Clamped Inputs  : " << w.clampedEvents << " (" << w.clampedPct << "%)\n";
        out << "  Event -> Exec   : p50=" << w.evToExecP50Ms << " ms | p95=" << w.evToExecP95Ms
            << " ms | max=" << w.evToExecMaxMs << " ms\n";
        out << "  Framerate       : avg " << w.avgFps << " FPS (dt p95=" << w.dtP95Ms
            << " ms, max=" << w.dtMaxMs << " ms, frames=" << w.frameCount << ")\n";
        out << "  SimClock        : max|phaseErr|=" << w.phaseErrMaxMs << " ms | Resyncs=" << w.resyncCount << "\n";
        out << "  Sync Deltas     : LatchMiss=" << w.latchMissDelta
            << " Overruns=" << w.overrunDelta
            << " Drains=" << w.drainDelta << "\n";
        out << "  Note            : " << w.summary << "\n";
    }

    return out.str();
}

bool copyReportToClipboard() {
    return geode::utils::clipboard::write(buildFullReportText());
}

std::string saveReportToFile() {
    std::filesystem::path dir = std::filesystem::path(geode::Mod::get()->getConfigDir().string()) / "reports";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        geode::log::error("BMI Report: failed to create dir {}: {}", dir.string(), ec.message());
        return "";
    }

    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    char fname[64];
    std::snprintf(fname, sizeof(fname), "bmi_report_%04d%02d%02d_%02d%02d%02d.txt",
        tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
        tm.tm_hour, tm.tm_min, tm.tm_sec);

    auto fullPath = dir / fname;
    std::ofstream ofs(fullPath);
    if (!ofs.is_open()) {
        geode::log::error("BMI Report: failed to write {}", fullPath.string());
        return "";
    }
    ofs << buildFullReportText();
    ofs.close();
    geode::log::info("BMI Report: saved to {}", fullPath.string());
    return fullPath.string();
}

} // namespace bmi::bench
