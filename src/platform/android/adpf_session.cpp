#include "adpf_session.hpp"
#include "../../core/config.hpp"
#include "../../core/status.hpp"
#include <Geode/Geode.hpp>
#include <algorithm>
#include <cstdlib>
#include <dlfcn.h>
#include <unistd.h>

namespace bmi::platform {

AdpfSession& AdpfSession::get() {
    static AdpfSession inst;
    return inst;
}

void AdpfSession::ensureApi() {
    if (m_apiChecked) return;
    m_apiChecked = true;

    auto& status = bmi::core::StatusRegistry::get();
    int api = status.apiLevel();
    if (api > 0 && api < 33) {
        m_available = false;
        return; // probeDeviceBasics() already marked Unsupported
    }

    void* lib = dlopen("libandroid.so", RTLD_NOW | RTLD_NOLOAD);
    if (!lib) lib = dlopen("libandroid.so", RTLD_NOW);
    if (!lib) {
        m_available = false;
        status.setBoth(
            bmi::core::SubsystemId::AdpfHint,
            bmi::core::Capability::Unsupported, "libandroid.so not loaded",
            bmi::core::RuntimeState::Off, "Unavailable"
        );
        return;
    }

    m_getManager    = reinterpret_cast<FnGetManager>(dlsym(lib, "APerformanceHint_getManager"));
    m_createSession = reinterpret_cast<FnCreateSession>(dlsym(lib, "APerformanceHint_createSession"));
    m_closeSession  = reinterpret_cast<FnCloseSession>(dlsym(lib, "APerformanceHint_closeSession"));
    m_updateTarget  = reinterpret_cast<FnUpdateTarget>(dlsym(lib, "APerformanceHint_updateTargetWorkDuration"));
    m_reportActual  = reinterpret_cast<FnReportActual>(dlsym(lib, "APerformanceHint_reportActualWorkDuration"));
    m_available     = (m_getManager && m_createSession && m_closeSession && m_reportActual);

    if (m_available) {
        status.setCapability(
            bmi::core::SubsystemId::AdpfHint,
            bmi::core::Capability::Supported,
            "APerformanceHint API available (API " + std::to_string(api) + ")"
        );
        if (!bmi::core::Config::get().adpfHint.load(std::memory_order_relaxed)) {
            status.setRuntime(bmi::core::SubsystemId::AdpfHint, bmi::core::RuntimeState::Off, "Disabled by user");
        }
    } else {
        status.setBoth(
            bmi::core::SubsystemId::AdpfHint,
            bmi::core::Capability::Unsupported, "APerformanceHint symbols missing (requires Android 13+)",
            bmi::core::RuntimeState::Off, "Unavailable"
        );
    }
}

void AdpfSession::probeOnStartup() {
    ensureApi();
}

void AdpfSession::closeIfOpen(const char* offReason) {
    if (m_session && m_closeSession) {
        m_closeSession(m_session);
        m_session      = nullptr;
        m_sessionTid   = 0;
        m_lastTargetNs = 0;
        geode::log::info("BMI: ADPF performance hint session closed");
    }
    if (m_available) {
        bmi::core::StatusRegistry::get().setRuntime(
            bmi::core::SubsystemId::AdpfHint,
            bmi::core::RuntimeState::Off,
            offReason ? offReason : "Disabled by user"
        );
    }
}

void AdpfSession::update(int64_t targetNs, int64_t actualWorkNs) {
    if (!bmi::core::Config::get().adpfHint.load(std::memory_order_relaxed)) {
        closeIfOpen("Disabled by user");
        return;
    }

    ensureApi();
    if (!m_available) return;

    if (targetNs <= 0) {
        bmi::core::StatusRegistry::get().setRuntime(
            bmi::core::SubsystemId::AdpfHint,
            bmi::core::RuntimeState::Paused,
            "Waiting for active target frame period"
        );
        return;
    }

    int32_t tid = static_cast<int32_t>(gettid());
    if (m_session && m_sessionTid != tid) {
        // GLThread changed across Activity recreation -> reopen cleanly for new tid
        m_closeSession(m_session);
        m_session      = nullptr;
        m_sessionTid   = 0;
        m_lastTargetNs = 0;
    }

    if (!m_session) {
        APerformanceHintManager* mgr = m_getManager();
        if (!mgr) {
            m_available = false;
            bmi::core::StatusRegistry::get().setBoth(
                bmi::core::SubsystemId::AdpfHint,
                bmi::core::Capability::Unsupported, "PowerHAL returned null APerformanceHintManager",
                bmi::core::RuntimeState::Off, "Unavailable"
            );
            return;
        }
        m_session = m_createSession(mgr, &tid, 1, targetNs);
        if (!m_session) {
            m_available = false;
            bmi::core::StatusRegistry::get().setBoth(
                bmi::core::SubsystemId::AdpfHint,
                bmi::core::Capability::Unsupported, "APerformanceHint_createSession failed",
                bmi::core::RuntimeState::Off, "Unavailable"
            );
            return;
        }
        m_sessionTid   = tid;
        m_lastTargetNs = targetNs;
        bmi::core::StatusRegistry::get().setRuntime(
            bmi::core::SubsystemId::AdpfHint,
            bmi::core::RuntimeState::Active,
            "ADPF session active on GLThread"
        );
    } else if (m_updateTarget && std::llabs(targetNs - m_lastTargetNs) > 50'000LL) {
        m_updateTarget(m_session, targetNs);
        m_lastTargetNs = targetNs;
    }

    int64_t clampedWork = std::clamp<int64_t>(actualWorkNs, 100'000LL, 50'000'000LL);
    m_reportActual(m_session, clampedWork);
}

} // namespace bmi::platform
