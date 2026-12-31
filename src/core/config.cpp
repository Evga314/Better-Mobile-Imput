#include "config.hpp"
#include "status.hpp"
#include <cmath>
#include <Geode/Geode.hpp>
#include <iomanip>
#include <sstream>

using namespace geode::prelude;

namespace bmi::core {

Config& Config::get() {
    static Config inst;
    return inst;
}

void Config::addListener(SettingGroup group, std::function<void()> callback) {
    const auto idx = static_cast<size_t>(group);
    if (idx >= static_cast<size_t>(SettingGroup::Count) || !callback) return;
    std::lock_guard<std::mutex> lock(m_listenerMutex);
    m_listeners[idx].push_back(std::move(callback));
}

void Config::notifyGroup(SettingGroup group) {
    const auto idx = static_cast<size_t>(group);
    if (idx >= static_cast<size_t>(SettingGroup::Count)) return;
    std::vector<std::function<void()>> copy;
    {
        std::lock_guard<std::mutex> lock(m_listenerMutex);
        copy = m_listeners[idx];
    }
    for (auto const& cb : copy) {
        if (cb) cb();
    }
}

void Config::loadAndListen() {
    if (m_loaded.exchange(true, std::memory_order_acq_rel)) return;

    auto* mod = Mod::get();

    unbufferedInput.store(mod->getSettingValue<bool>("unbuffered-input"), std::memory_order_relaxed);
    filterMove.store(mod->getSettingValue<bool>("filter-action-move"), std::memory_order_relaxed);

    disableVsync.store(mod->getSettingValue<bool>("disable-vsync"), std::memory_order_relaxed);
    enableFpsLimit.store(mod->getSettingValue<bool>("enable-fps-limit"), std::memory_order_relaxed);
    targetFps.store(limits::clampTargetFps(mod->getSettingValue<int64_t>("target-fps")), std::memory_order_relaxed);
    vsyncAnchor.store(mod->getSettingValue<bool>("soft-pll"), std::memory_order_relaxed);
    vsyncMarginMs.store(limits::clampVsyncMarginMs(mod->getSettingValue<double>("pll-margin-ms")), std::memory_order_relaxed);
    notifyDesync.store(mod->getSettingValue<bool>("notify-desync"), std::memory_order_relaxed);
    notifySimResync.store(mod->getSettingValue<bool>("notify-sim-resync"), std::memory_order_relaxed);
    notifyTpsMismatch.store(mod->getSettingValue<bool>("notify-tps-mismatch"), std::memory_order_relaxed);
    notifyFallback.store(mod->getSettingValue<bool>("notify-fallback"), std::memory_order_relaxed);
    adpfHint.store(mod->getSettingValue<bool>("adpf-hint"), std::memory_order_relaxed);

    cbfEnabled.store(mod->getSettingValue<bool>("cbf-enabled"), std::memory_order_relaxed);
    clickOnSteps.store(mod->getSettingValue<bool>("click-on-steps"), std::memory_order_relaxed);
    safeMode.store(mod->getSettingValue<bool>("safe-mode"), std::memory_order_relaxed);
    precisionFix.store(mod->getSettingValue<bool>("precision-fix"), std::memory_order_relaxed);
    // One-time API < 34 safety init: 1 ms quantized timestamps benefit from 1.0 ms Input Window
    if (!mod->getSavedValue<bool>("input-window-api-init", false)) {
        mod->setSavedValue<bool>("input-window-api-init", true);
        int api = StatusRegistry::get().apiLevel();
        double curWin = mod->getSettingValue<double>("input-window-ms");
        if (api > 0 && api < 34 && std::abs(curWin) < 1e-6) {
            mod->setSettingValue<double>("input-window-ms", 1.0);
        }
    }
    inputWindowMs.store(limits::clampInputWindowMs(mod->getSettingValue<double>("input-window-ms")), std::memory_order_relaxed);
    customTpsSupport.store(mod->getSettingValue<bool>("custom-tps-support"), std::memory_order_relaxed);
    customTpsValue.store(limits::clampCustomTps(mod->getSettingValue<double>("custom-tps-value")), std::memory_order_relaxed);
    midStepSpawnSync.store(mod->getSettingValue<bool>("midstep-spawn-sync"), std::memory_order_relaxed);

    debugLog.store(mod->getSettingValue<bool>("debug-logging"), std::memory_order_relaxed);

    listenForSettingChanges<bool>("unbuffered-input", [](bool v) {
        auto& c = Config::get();
        c.unbufferedInput.store(v, std::memory_order_relaxed);
        c.inputApplyPending.store(true, std::memory_order_release);
        c.notifyGroup(SettingGroup::Input);
    });
    listenForSettingChanges<bool>("filter-action-move", [](bool v) {
        auto& c = Config::get();
        c.filterMove.store(v, std::memory_order_relaxed);
        c.notifyGroup(SettingGroup::Input);
    });

    listenForSettingChanges<bool>("disable-vsync", [](bool v) {
        auto& c = Config::get();
        c.disableVsync.store(v, std::memory_order_relaxed);
        c.resetTimerPending.store(true, std::memory_order_release);
        c.notifyGroup(SettingGroup::Display);
    });
    listenForSettingChanges<bool>("enable-fps-limit", [](bool v) {
        auto& c = Config::get();
        c.enableFpsLimit.store(v, std::memory_order_relaxed);
        c.resetTimerPending.store(true, std::memory_order_release);
        c.notifyGroup(SettingGroup::Display);
    });
    listenForSettingChanges<int64_t>("target-fps", [](int64_t v) {
        auto& c = Config::get();
        c.targetFps.store(limits::clampTargetFps(v), std::memory_order_relaxed);
        c.resetTimerPending.store(true, std::memory_order_release);
        c.notifyGroup(SettingGroup::Display);
    });
    listenForSettingChanges<bool>("soft-pll", [](bool v) {
        auto& c = Config::get();
        c.vsyncAnchor.store(v, std::memory_order_relaxed);
        c.resetTimerPending.store(true, std::memory_order_release);
        c.notifyGroup(SettingGroup::Display);
    });
    listenForSettingChanges<double>("pll-margin-ms", [](double v) {
        auto& c = Config::get();
        c.vsyncMarginMs.store(limits::clampVsyncMarginMs(v), std::memory_order_relaxed);
        c.notifyGroup(SettingGroup::Display);
    });
    listenForSettingChanges<bool>("notify-desync", [](bool v) {
        auto& c = Config::get();
        c.notifyDesync.store(v, std::memory_order_relaxed);
        c.notifyGroup(SettingGroup::Diagnostics);
    });
    listenForSettingChanges<bool>("notify-sim-resync", [](bool v) {
        auto& c = Config::get();
        c.notifySimResync.store(v, std::memory_order_relaxed);
        c.notifyGroup(SettingGroup::Diagnostics);
    });
    listenForSettingChanges<bool>("notify-tps-mismatch", [](bool v) {
        auto& c = Config::get();
        c.notifyTpsMismatch.store(v, std::memory_order_relaxed);
        c.notifyGroup(SettingGroup::Diagnostics);
    });
    listenForSettingChanges<bool>("notify-fallback", [](bool v) {
        auto& c = Config::get();
        c.notifyFallback.store(v, std::memory_order_relaxed);
        c.notifyGroup(SettingGroup::Diagnostics);
    });
    listenForSettingChanges<bool>("adpf-hint", [](bool v) {
        auto& c = Config::get();
        c.adpfHint.store(v, std::memory_order_relaxed);
        c.notifyGroup(SettingGroup::Display);
    });

    listenForSettingChanges<bool>("cbf-enabled", [](bool v) {
        auto& c = Config::get();
        c.cbfEnabled.store(v, std::memory_order_relaxed);
        c.notifyGroup(SettingGroup::Physics);
    });
    listenForSettingChanges<bool>("click-on-steps", [](bool v) {
        auto& c = Config::get();
        c.clickOnSteps.store(v, std::memory_order_relaxed);
        c.notifyGroup(SettingGroup::Physics);
    });
    listenForSettingChanges<bool>("safe-mode", [](bool v) {
        auto& c = Config::get();
        c.safeMode.store(v, std::memory_order_relaxed);
        c.notifyGroup(SettingGroup::Physics);
    });
    listenForSettingChanges<bool>("precision-fix", [](bool v) {
        auto& c = Config::get();
        c.precisionFix.store(v, std::memory_order_relaxed);
        c.notifyGroup(SettingGroup::Physics);
    });
    listenForSettingChanges<double>("input-window-ms", [](double v) {
        auto& c = Config::get();
        c.inputWindowMs.store(limits::clampInputWindowMs(v), std::memory_order_relaxed);
        c.notifyGroup(SettingGroup::Physics);
    });
    listenForSettingChanges<bool>("custom-tps-support", [](bool v) {
        auto& c = Config::get();
        c.customTpsSupport.store(v, std::memory_order_relaxed);
        c.notifyGroup(SettingGroup::Physics);
    });
    listenForSettingChanges<double>("custom-tps-value", [](double v) {
        auto& c = Config::get();
        c.customTpsValue.store(limits::clampCustomTps(v), std::memory_order_relaxed);
        c.notifyGroup(SettingGroup::Physics);
    });
    listenForSettingChanges<bool>("midstep-spawn-sync", [](bool v) {
        auto& c = Config::get();
        c.midStepSpawnSync.store(v, std::memory_order_relaxed);
        c.notifyGroup(SettingGroup::Physics);
    });

    listenForSettingChanges<bool>("debug-logging", [](bool v) {
        auto& c = Config::get();
        c.debugLog.store(v, std::memory_order_relaxed);
        c.notifyGroup(SettingGroup::Diagnostics);
    });
}

std::string Config::formatSummary() const {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2);
    oss << "  Input   : unbuffered=" << (unbufferedInput.load() ? "ON" : "OFF")
        << ", filterMove=" << (filterMove.load() ? "ON" : "OFF") << "\n";
    oss << "  Display : disableVsync=" << (disableVsync.load() ? "ON" : "OFF")
        << ", fpsLimit=" << (enableFpsLimit.load() ? "ON" : "OFF")
        << ", targetFps=" << targetFps.load()
        << ", vsyncAnchor=" << (vsyncAnchor.load() ? "ON" : "OFF")
        << ", margin=" << vsyncMarginMs.load() << "ms"
        << ", notifyDesync=" << (notifyDesync.load() ? "ON" : "OFF")
        << ", adpf=" << (adpfHint.load() ? "ON" : "OFF") << "\n";
    oss << "  Physics : cbf=" << (cbfEnabled.load() ? "ON" : "OFF")
        << ", cos=" << (clickOnSteps.load() ? "ON" : "OFF")
        << ", safeMode=" << (safeMode.load() ? "ON" : "OFF")
        << ", precisionFix=" << (precisionFix.load() ? "ON" : "OFF")
        << ", inputWin=" << inputWindowMs.load() << "ms"
        << ", customTps=" << (customTpsSupport.load() ? "ON" : "OFF")
        << ", manualTps=" << customTpsValue.load()
        << ", spawnSync=" << (midStepSpawnSync.load() ? "ON" : "OFF") << "\n";
    oss << "  Diag    : debugLog=" << (debugLog.load() ? "ON" : "OFF")
        << ", notify=[drift=" << (notifyDesync.load() ? "ON" : "OFF")
        << ", resync=" << (notifySimResync.load() ? "ON" : "OFF")
        << ", tps=" << (notifyTpsMismatch.load() ? "ON" : "OFF")
        << ", fallback=" << (notifyFallback.load() ? "ON" : "OFF") << "]\n";
    return oss.str();
}

} // namespace bmi::core
