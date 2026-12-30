#pragma once
#include "limits.hpp"
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace bmi::core {

enum class SettingGroup : uint8_t {
    Input = 0,
    Display,
    Physics,
    Diagnostics,
    Count
};

class Config {
public:
    static Config& get();

    // Loads initial values from Geode Mod settings and registers change listeners (idempotent)
    void loadAndListen();

    // Higher layers subscribe here so Core never depends on Platform / Sync / Physics / UI
    void addListener(SettingGroup group, std::function<void()> callback);

    std::string formatSummary() const;

    // Input
    std::atomic<bool>    unbufferedInput{true};
    std::atomic<bool>    filterMove{true};

    // Display & Frame Pacing
    std::atomic<bool>    disableVsync{true};
    std::atomic<bool>    enableFpsLimit{true};
    std::atomic<int64_t> targetFps{limits::kTargetFpsDefault};
    std::atomic<bool>    vsyncAnchor{true};
    std::atomic<double>  vsyncMarginMs{limits::kVsyncMarginDefaultMs};
    std::atomic<bool>    notifyDesync{true};
    std::atomic<bool>    notifySimResync{true};
    std::atomic<bool>    notifyTpsMismatch{true};
    std::atomic<bool>    notifyFallback{true};
    std::atomic<bool>    adpfHint{false};

    // Physics (Embedded CBF)
    std::atomic<bool>    cbfEnabled{true};
    std::atomic<bool>    clickOnSteps{false};
    std::atomic<bool>    safeMode{false};
    std::atomic<bool>    precisionFix{true};
    std::atomic<double>  inputWindowMs{limits::kInputWindowDefaultMs};
    std::atomic<bool>    customTpsSupport{false};
    std::atomic<double>  customTpsValue{limits::kCustomTpsDefault};
    std::atomic<bool>    midStepSpawnSync{false};

    // Diagnostics
    std::atomic<bool>    debugLog{false};

    // Runtime dirty signals (consumed atomically by Platform / Sync)
    std::atomic<bool>    inputApplyPending{true};
    std::atomic<bool>    resetTimerPending{false};

private:
    Config() = default;
    void notifyGroup(SettingGroup group);

    std::atomic<bool> m_loaded{false};
    mutable std::mutex m_listenerMutex;
    std::array<std::vector<std::function<void()>>, static_cast<size_t>(SettingGroup::Count)> m_listeners;
};

} // namespace bmi::core
