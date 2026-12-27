// MidStepSpawnSync overview:
// Fixes CBF physics/trigger ordering bugs where a mid-step click queues a delayed Spawn
// trigger that would otherwise fire before Move/Rotate triggers on the same tick.
// Buffers newly added m_spawnTriggerActions entries during mid-step handleButton and
// flushes them on the next full tick boundary.

#include "spawn_sync.hpp"
#include "../core/config.hpp"
#include "../core/status.hpp"
#include <Geode/Geode.hpp>
#include <Geode/modify/GJEffectManager.hpp>
#include <iterator>

using namespace geode::prelude;

namespace bmi::physics {

MidStepSpawnSync& MidStepSpawnSync::get() {
    static MidStepSpawnSync inst;
    return inst;
}

void MidStepSpawnSync::syncRuntimeStatus() {
    auto& status = bmi::core::StatusRegistry::get();
    auto& cfg    = bmi::core::Config::get();

    bool cbfOn = cfg.cbfEnabled.load(std::memory_order_relaxed);
    bool optOn = cfg.midStepSpawnSync.load(std::memory_order_relaxed);

    if (!status.isUsable(bmi::core::SubsystemId::SpawnSyncHook)) {
        clear();
        status.setRuntime(bmi::core::SubsystemId::SpawnSyncHook, bmi::core::RuntimeState::Off, "Hook unavailable");
        return;
    }

    if (cbfOn && optOn) {
        status.setRuntime(
            bmi::core::SubsystemId::SpawnSyncHook,
            bmi::core::RuntimeState::Active,
            "Deferring mid-step Spawn triggers to next tick"
        );
    } else {
        clear();
        status.setRuntime(
            bmi::core::SubsystemId::SpawnSyncHook,
            bmi::core::RuntimeState::Off,
            cbfOn ? "Disabled by user" : "CBF OFF"
        );
    }
}

MidStepSpawnSync::Capture MidStepSpawnSync::beforeHandleButton(PlayLayer* pl, bool midStep) {
    Capture cap{};
    if (!midStep || !pl || !pl->m_effectManager) return cap;

    auto& cfg = bmi::core::Config::get();
    if (!cfg.cbfEnabled.load(std::memory_order_relaxed) ||
        !cfg.midStepSpawnSync.load(std::memory_order_relaxed)) {
        return cap;
    }
    if (!bmi::core::StatusRegistry::get().isUsable(bmi::core::SubsystemId::SpawnSyncHook)) {
        return cap;
    }

    cap.em        = pl->m_effectManager;
    cap.prevCount = cap.em->m_spawnTriggerActions.size();
    return cap;
}

void MidStepSpawnSync::afterHandleButton(const Capture& cap) {
    if (!cap.em) return;
    auto& vec = cap.em->m_spawnTriggerActions;
    if (vec.size() <= cap.prevCount) return;

    if (m_owner != cap.em) {
        m_deferred.clear();
        m_owner = cap.em;
    }
    m_deferred.insert(
        m_deferred.end(),
        std::make_move_iterator(vec.begin() + static_cast<std::ptrdiff_t>(cap.prevCount)),
        std::make_move_iterator(vec.end())
    );
    vec.erase(vec.begin() + static_cast<std::ptrdiff_t>(cap.prevCount), vec.end());
}

void MidStepSpawnSync::flushAfterUpdate(GJEffectManager* em) {
    if (!em || m_owner != em || m_deferred.empty()) return;

    auto& cfg = bmi::core::Config::get();
    if (!cfg.cbfEnabled.load(std::memory_order_relaxed) ||
        !cfg.midStepSpawnSync.load(std::memory_order_relaxed)) {
        clear();
        return;
    }

    auto& vec = em->m_spawnTriggerActions;
    vec.insert(
        vec.end(),
        std::make_move_iterator(m_deferred.begin()),
        std::make_move_iterator(m_deferred.end())
    );
    m_deferred.clear();
}

void MidStepSpawnSync::clear() {
    m_deferred.clear();
    m_owner = nullptr;
}

} // namespace bmi::physics

class $modify(BmiSpawnSyncEffect, GJEffectManager) {
    static void onModify(auto& self) {
        auto res = self.setHookPriority("GJEffectManager::updateSpawnTriggers", Priority::Normal);
        auto& status = bmi::core::StatusRegistry::get();
        if (res.isOk()) {
            status.setCapability(
                bmi::core::SubsystemId::SpawnSyncHook,
                bmi::core::Capability::Supported,
                "GJEffectManager::updateSpawnTriggers hooked"
            );
        } else {
            status.setCapability(
                bmi::core::SubsystemId::SpawnSyncHook,
                bmi::core::Capability::Unsupported,
                "GJEffectManager::updateSpawnTriggers hook unavailable"
            );
        }
        bmi::physics::MidStepSpawnSync::get().syncRuntimeStatus();
    }

    void updateSpawnTriggers(float dt) {
        GJEffectManager::updateSpawnTriggers(dt);
        bmi::physics::MidStepSpawnSync::get().flushAfterUpdate(this);
    }
};
