#include "cbf_adapter.hpp"
#include "sim_clock.hpp"
#include "../bench/trace_collector.hpp"
#include "../core/config.hpp"
#include "../core/status.hpp"
#include <algorithm>
#include <cmath>

namespace bmi::physics::cbf_adapter {

void init() {
    bmi::core::Config::get().addListener(bmi::core::SettingGroup::Physics, []() {
        syncSettingsFromConfig();
    });
    syncSettingsFromConfig();
}

void syncSettingsFromConfig() {
    auto& cfg = bmi::core::Config::get();
    bool en  = cfg.cbfEnabled.load(std::memory_order_relaxed);
    bool cos = cfg.clickOnSteps.load(std::memory_order_relaxed);
    bool sm  = cfg.safeMode.load(std::memory_order_relaxed);
    bool pf  = cfg.precisionFix.load(std::memory_order_relaxed);

    applyUpstreamSettings(en, cos, sm, pf);

    auto& status = bmi::core::StatusRegistry::get();
    if (en && pf) {
        status.setRuntime(
            bmi::core::SubsystemId::TouchTimestamps,
            bmi::core::RuntimeState::Active,
            "Used by Android Precision Fix (SimClock)"
        );
    } else {
        status.setRuntime(
            bmi::core::SubsystemId::TouchTimestamps,
            bmi::core::RuntimeState::Off,
            en ? "Precision Fix OFF" : "CBF OFF (100% vanilla physics)"
        );
    }
}

void onFrameStart(bool /*skipped*/) {
    bmi::bench::TraceCollector::get().poll();
}

void onLevelReset() {
    AndroidSimClock::get().reset();
    bmi::bench::TraceCollector::get().onReset();
}

void onCalculateSteps(PlayLayer* /*pl*/, double /*modifiedDelta*/, float /*timewarp*/, bool /*cbfDisabled*/) {
    // Stage 3: CustomTpsTracker::onFrame
}

void onProcessCommands() {
    // Stage 3: CustomTpsTracker::onProcessCommands
}

int calculateVanillaStepCount(double delta, float timewarp, bool /*forceVanilla*/) {
    return static_cast<int>(std::round(std::max(1.0, ((delta * 60.0) / std::min(1.0f, timewarp)) * 4.0)));
}

bool tryBuildAndroidStepQueue(
    PlayLayer* pl,
    int stepCount,
    double modifiedDelta,
    float timewarp,
    double currentFrameTime,
    double& lastFrameTime,
    bool& firstFrame,
    bool& skipUpdate,
    std::vector<PlayerButtonCommand>& inputVector,
    std::deque<Step>& stepQueue
) {
    return AndroidSimClock::get().tryBuildStepQueue(
        pl, stepCount, modifiedDelta, timewarp, currentFrameTime,
        lastFrameTime, firstFrame, skipUpdate, inputVector, stepQueue
    );
}

ButtonHookGuard beforeHandleButton(PlayLayer* pl, bool /*midStep*/) {
    bmi::bench::TraceCollector::get().onExec(pl);
    // Stage 3: MidStepSpawnSync::beforeHandleButton
    return {};
}

void afterHandleButton(const ButtonHookGuard& /*guard*/) {
    // Stage 3: MidStepSpawnSync::afterHandleButton
}

} // namespace bmi::physics::cbf_adapter
