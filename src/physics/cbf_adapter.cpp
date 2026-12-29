#include "cbf_adapter.hpp"
#include "custom_tps.hpp"
#include "sim_clock.hpp"
#include "spawn_sync.hpp"
#include "../bench/trace_collector.hpp"
#include "../core/clock.hpp"
#include "../core/config.hpp"
#include "../core/status.hpp"

namespace bmi::physics::cbf_adapter {

namespace {
FrameStartHook g_frameStartHook = nullptr;
} // namespace

void setFrameStartHook(FrameStartHook hook) {
    g_frameStartHook = hook;
}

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

    if (!en || !cfg.customTpsSupport.load(std::memory_order_relaxed)) {
        CustomTpsTracker::get().reset(true);
    }
    MidStepSpawnSync::get().syncRuntimeStatus();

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

void onSchedulerUpdate(double rawDt) {
    AndroidSimClock::get().onSchedulerUpdate(rawDt);
}

void onGameUpdate(GJBaseGameLayer* gbl, double rawUpdateDt) {
    AndroidSimClock::get().onGameUpdate(gbl, rawUpdateDt);
}

void onFrameStart(bool skipped) {
    bmi::bench::TraceCollector::get().poll();
    if (g_frameStartHook) {
        g_frameStartHook(PlayLayer::get(), bmi::clock::nowMonotonicNs());
    }
    if (skipped) {
        MidStepSpawnSync::get().clear();
        AndroidSimClock::get().reset();
        CustomTpsTracker::get().reset(false);
    }
}

void onLevelReset() {
    MidStepSpawnSync::get().clear();
    AndroidSimClock::get().reset();
    CustomTpsTracker::get().reset(false);
    bmi::bench::TraceCollector::get().onReset();
}

void onCalculateSteps(PlayLayer* pl, double rawGameDelta, double modifiedDelta, float timewarp, bool cbfDisabled) {
    CustomTpsTracker::get().onFrame(pl, modifiedDelta, timewarp, cbfDisabled);
    AndroidSimClock::get().onGetModifiedDelta(pl, rawGameDelta, modifiedDelta, timewarp, cbfDisabled);
}

void onProcessCommands() {
    CustomTpsTracker::get().onProcessCommands();
}

int calculateVanillaStepCount(double delta, float timewarp, bool forceVanilla) {
    return CustomTpsTracker::get().calculateVanillaStepCount(delta, timewarp, forceVanilla);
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

ButtonHookGuard beforeHandleButton(PlayLayer* pl, bool midStep) {
    bmi::bench::TraceCollector::get().onExec(pl);
    auto cap = MidStepSpawnSync::get().beforeHandleButton(pl, midStep);
    return ButtonHookGuard{cap.em, cap.prevCount};
}

void afterHandleButton(const ButtonHookGuard& guard) {
    MidStepSpawnSync::get().afterHandleButton(
        MidStepSpawnSync::Capture{guard.effectManager, guard.prevSpawnCnt}
    );
}

} // namespace bmi::physics::cbf_adapter
