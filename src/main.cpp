#include "core/clock.hpp"
#include "core/config.hpp"
#include "core/status.hpp"
#include "physics/cbf_adapter.hpp"
#include "platform/android/touch_bridge.hpp"
#include <Geode/Geode.hpp>
#include <Geode/modify/CCDirector.hpp>

using namespace geode::prelude;

$on_mod(Loaded) {
    auto& status = bmi::core::StatusRegistry::get();
    auto& cfg    = bmi::core::Config::get();

    status.probeDeviceBasics();
    cfg.loadAndListen();
    bmi::physics::cbf_adapter::init();

    log::info(
        "Better Mobile Input {} loaded (Geode {}, Stage 3 CBF Extensions)\n[Config]\n{}[Status]\n{}",
        Mod::get()->getVersion().toVString(),
        Loader::get()->getVersion().toVString(),
        cfg.formatSummary(),
        status.formatSummary()
    );
}

class $modify(BmiDirector, CCDirector) {
    void drawScene() {
        auto& cfg    = bmi::core::Config::get();
        auto& bridge = bmi::platform::TouchBridge::get();

        if (cfg.inputApplyPending.exchange(false, std::memory_order_acq_rel)) {
            bridge.applyInputSettings(cfg.unbufferedInput.load(std::memory_order_relaxed));
        }

        bridge.pollAsyncStatus();
        bridge.syncMoveFilterState();

        CCDirector::drawScene();
    }
};
