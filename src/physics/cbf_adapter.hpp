#pragma once
#include "cbf_upstream/includes.hpp"
#include <Geode/binding/PlayLayer.hpp>
#include <cstddef>
#include <deque>
#include <vector>

class GJBaseGameLayer;
class GJEffectManager;

namespace bmi::physics::cbf_adapter {

// Opaque handle passed from beforeHandleButton -> afterHandleButton (extended in Stage 3 for SpawnSync)
struct ButtonHookGuard {
    GJEffectManager* effectManager = nullptr;
    size_t           prevSpawnCnt  = 0;
};

// Implemented inside third_party/cbf_upstream/main.cpp (single clean entry point)
void applyUpstreamSettings(bool cbfEnabled, bool clickOnSteps, bool safeMode, bool precisionFix);

// Optional frame-start callback invoked on GLThread right before GJBaseGameLayer::update
using FrameStartHook = void (*)(PlayLayer* pl, int64_t frameNowNs);
void setFrameStartHook(FrameStartHook hook);

// Initializes adapter, subscribes to Config::SettingGroup::Physics, and syncs initial state
void init();
void syncSettingsFromConfig();

// Minimal hooks called from third_party/cbf_upstream/main.cpp
void onSchedulerUpdate(double rawDt);
void onGameUpdate(GJBaseGameLayer* gbl, double rawUpdateDt);
void onFrameStart(bool skipped);
void onLevelReset();
void onCalculateSteps(PlayLayer* pl, double rawGameDelta, double modifiedDelta, float timewarp, bool cbfDisabled);
void onProcessCommands();
int  calculateVanillaStepCount(double delta, float timewarp, bool forceVanilla);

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
);

ButtonHookGuard beforeHandleButton(PlayLayer* pl, bool midStep);
void            afterHandleButton(const ButtonHookGuard& guard);

} // namespace bmi::physics::cbf_adapter
