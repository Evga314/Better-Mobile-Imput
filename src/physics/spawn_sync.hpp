#pragma once
#include <Geode/binding/GJEffectManager.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <Geode/binding/SpawnTriggerAction.hpp>
#include <cstddef>
#include <vector>

namespace bmi::physics {

class MidStepSpawnSync {
public:
    static MidStepSpawnSync& get();

    struct Capture {
        GJEffectManager* em        = nullptr;
        size_t           prevCount = 0;
    };

    // Updates StatusRegistry RuntimeState based on current Capability + Config
    void syncRuntimeStatus();

    Capture beforeHandleButton(PlayLayer* pl, bool midStep);
    void    afterHandleButton(const Capture& cap);
    void    flushAfterUpdate(GJEffectManager* em);
    void    clear();

private:
    MidStepSpawnSync() = default;

    GJEffectManager*                m_owner = nullptr;
    std::vector<SpawnTriggerAction> m_deferred;
};

} // namespace bmi::physics
