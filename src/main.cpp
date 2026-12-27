#include "core/clock.hpp"
#include "core/config.hpp"
#include "core/status.hpp"
#include <Geode/Geode.hpp>

using namespace geode::prelude;

$on_mod(Loaded) {
    auto& status = bmi::core::StatusRegistry::get();
    auto& cfg    = bmi::core::Config::get();

    status.probeDeviceBasics();
    cfg.loadAndListen();

    auto logIfDebug = [](const char* groupName) {
        auto& c = bmi::core::Config::get();
        if (c.debugLog.load(std::memory_order_relaxed)) {
            log::info("BMI Config [{}] updated:\n{}", groupName, c.formatSummary());
        }
    };
    cfg.addListener(bmi::core::SettingGroup::Input,       [=]() { logIfDebug("Input"); });
    cfg.addListener(bmi::core::SettingGroup::Display,     [=]() { logIfDebug("Display"); });
    cfg.addListener(bmi::core::SettingGroup::Physics,     [=]() { logIfDebug("Physics"); });
    cfg.addListener(bmi::core::SettingGroup::Diagnostics, [=]() { logIfDebug("Diagnostics"); });

    log::info(
        "Better Mobile Input {} loaded (Geode {}, Stage 1 Core)\n[Config]\n{}[Status]\n{}",
        Mod::get()->getVersion().toVString(),
        Loader::get()->getVersion().toVString(),
        cfg.formatSummary(),
        status.formatSummary()
    );
}
