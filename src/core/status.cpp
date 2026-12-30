#include "status.hpp"
#include <Geode/Geode.hpp>
#include <sstream>

#ifdef __ANDROID__
#include <android/api-level.h>
#endif

namespace bmi::core {

StatusRegistry::StatusRegistry() {
    for (auto& c : m_capCache) {
        c.store(Capability::Unknown, std::memory_order_relaxed);
    }
}

StatusRegistry& StatusRegistry::get() {
    static StatusRegistry inst;
    return inst;
}

const char* subsystemName(SubsystemId id) {
    switch (id) {
        case SubsystemId::EglAsyncSwap:    return "EGL Async Swap";
        case SubsystemId::PostSwapHook:    return "Post-Swap Pacing Hook";
        case SubsystemId::DisplayMonitor:  return "Display Refresh Monitor";
        case SubsystemId::VsyncAnchor:     return "Hardware VSync Anchor";
        case SubsystemId::UnbufferedTouch: return "Unbuffered Touch Dispatch";
        case SubsystemId::TouchTimestamps: return "Kernel Touch Timestamps";
        case SubsystemId::TouchBridge:     return "Touch Bridge (MOVE / Probe)";
        case SubsystemId::AdpfHint:        return "Android ADPF Hint";
        case SubsystemId::SpawnSyncHook:   return "Mid-Step Spawn Sync Hook";
        case SubsystemId::Count:           return "Unknown";
    }
    return "Unknown";
}

const char* capabilityStr(Capability cap) {
    switch (cap) {
        case Capability::Unknown:     return "UNKNOWN";
        case Capability::Supported:   return "SUPPORTED";
        case Capability::Limited:     return "LIMITED";
        case Capability::Unsupported: return "UNSUPPORTED";
    }
    return "UNKNOWN";
}

const char* runtimeStateStr(RuntimeState st) {
    switch (st) {
        case RuntimeState::Off:        return "OFF";
        case RuntimeState::Active:     return "ACTIVE";
        case RuntimeState::Paused:     return "PAUSED";
        case RuntimeState::Recovering: return "RECOVERING";
    }
    return "OFF";
}

void StatusRegistry::probeDeviceBasics() {
    int api = 0;
#ifdef __ANDROID__
    api = android_get_device_api_level();
#endif
    m_apiLevel.store(api, std::memory_order_relaxed);

    if (api >= 34) {
        setCapability(
            SubsystemId::TouchTimestamps,
            Capability::Supported,
            "Android API " + std::to_string(api) + " (nanosecond kernel timestamps)"
        );
    } else if (api > 0) {
        setCapability(
            SubsystemId::TouchTimestamps,
            Capability::Limited,
            "Android API " + std::to_string(api) + " (1ms timestamp granularity; API 34+ needed for ns)"
        );
    } else {
        setCapability(SubsystemId::TouchTimestamps, Capability::Unknown, "Unknown Android API level");
    }

    if (api > 0 && api < 26) {
        setBoth(
            SubsystemId::TouchBridge,
            Capability::Unsupported,
            "Requires Android 8.0+ (API 26) for InMemoryDexClassLoader; current API " + std::to_string(api),
            RuntimeState::Off,
            "Unavailable on API < 26"
        );
        setBoth(
            SubsystemId::VsyncAnchor,
            Capability::Unsupported,
            "Requires Android 8.0+ (API 26) for EGL_ANDROID_get_frame_timestamps; current API " + std::to_string(api),
            RuntimeState::Off,
            "Using fixed-FPS fallback"
        );
    }

    if (api > 0 && api < 30) {
        setBoth(
            SubsystemId::UnbufferedTouch,
            Capability::Unsupported,
            "Requires Android 11+ (API 30); current API " + std::to_string(api),
            RuntimeState::Off,
            "Unavailable on API < 30"
        );
    }

    if (api > 0 && api < 33) {
        setBoth(
            SubsystemId::AdpfHint,
            Capability::Unsupported,
            "Requires Android 13+ (API 33); current API " + std::to_string(api),
            RuntimeState::Off,
            "Unavailable on API < 33"
        );
    }
}

void StatusRegistry::setCapability(SubsystemId id, Capability cap, std::string detail) {
    const auto idx = static_cast<size_t>(id);
    if (idx >= kSubsystemCount) return;

    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto& entry = m_entries[idx];
        if (entry.capability != cap || entry.capDetail != detail) {
            entry.capability = cap;
            entry.capDetail  = detail;
            m_capCache[idx].store(cap, std::memory_order_release);
            changed = true;
        }
    }
    if (changed) {
        m_revision.fetch_add(1, std::memory_order_release);
        if (cap == Capability::Unsupported) {
            geode::log::warn("BMI Cap [{}] -> {} ({})", subsystemName(id), capabilityStr(cap), detail);
        } else {
            geode::log::info("BMI Cap [{}] -> {} ({})", subsystemName(id), capabilityStr(cap), detail);
        }
    }
}

void StatusRegistry::setRuntime(SubsystemId id, RuntimeState state, std::string detail) {
    const auto idx = static_cast<size_t>(id);
    if (idx >= kSubsystemCount) return;

    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto& entry = m_entries[idx];
        if (entry.runtime != state || entry.runtimeDetail != detail) {
            entry.runtime       = state;
            entry.runtimeDetail = detail;
            changed = true;
        }
    }
    if (changed) {
        m_revision.fetch_add(1, std::memory_order_release);
        geode::log::info("BMI State [{}] -> {} ({})", subsystemName(id), runtimeStateStr(state), detail);
    }
}

void StatusRegistry::setBoth(
    SubsystemId id,
    Capability cap, std::string capDetail,
    RuntimeState state, std::string runtimeDetail
) {
    const auto idx = static_cast<size_t>(id);
    if (idx >= kSubsystemCount) return;

    bool capChanged = false;
    bool rtChanged  = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto& entry = m_entries[idx];
        if (entry.capability != cap || entry.capDetail != capDetail) {
            entry.capability = cap;
            entry.capDetail  = capDetail;
            m_capCache[idx].store(cap, std::memory_order_release);
            capChanged = true;
        }
        if (entry.runtime != state || entry.runtimeDetail != runtimeDetail) {
            entry.runtime       = state;
            entry.runtimeDetail = runtimeDetail;
            rtChanged = true;
        }
    }
    if (capChanged || rtChanged) {
        m_revision.fetch_add(1, std::memory_order_release);
        if (capChanged) {
            if (cap == Capability::Unsupported) {
                geode::log::warn("BMI Cap [{}] -> {} ({})", subsystemName(id), capabilityStr(cap), capDetail);
            } else {
                geode::log::info("BMI Cap [{}] -> {} ({})", subsystemName(id), capabilityStr(cap), capDetail);
            }
        }
        if (rtChanged) {
            geode::log::info("BMI State [{}] -> {} ({})", subsystemName(id), runtimeStateStr(state), runtimeDetail);
        }
    }
}

SubsystemStatus StatusRegistry::getStatus(SubsystemId id) const {
    const auto idx = static_cast<size_t>(id);
    if (idx >= kSubsystemCount) return {};
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_entries[idx];
}

std::array<SubsystemStatus, kSubsystemCount> StatusRegistry::snapshotAll() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_entries;
}

bool StatusRegistry::isUsable(SubsystemId id) const {
    const auto idx = static_cast<size_t>(id);
    if (idx >= kSubsystemCount) return false;
    const Capability cap = m_capCache[idx].load(std::memory_order_acquire);
    return cap == Capability::Supported || cap == Capability::Limited;
}

bool StatusRegistry::isFullySupported(SubsystemId id) const {
    const auto idx = static_cast<size_t>(id);
    if (idx >= kSubsystemCount) return false;
    return m_capCache[idx].load(std::memory_order_acquire) == Capability::Supported;
}

std::string StatusRegistry::formatSummary() const {
    auto snap = snapshotAll();
    std::ostringstream oss;
    oss << "Android API: " << apiLevel() << "\n";
    for (size_t i = 0; i < kSubsystemCount; ++i) {
        auto id = static_cast<SubsystemId>(i);
        auto const& s = snap[i];
        oss << "  - " << subsystemName(id)
            << ": Cap=" << capabilityStr(s.capability);
        if (!s.capDetail.empty()) oss << " (" << s.capDetail << ")";
        oss << " | State=" << runtimeStateStr(s.runtime);
        if (!s.runtimeDetail.empty()) oss << " (" << s.runtimeDetail << ")";
        oss << "\n";
    }
    return oss.str();
}

void StatusRegistry::pushDeferredWarning(std::string msg) {
    if (msg.empty()) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const auto& existing : m_pendingWarnings) {
        if (existing == msg) return;
    }
    if (m_pendingWarnings.size() < 8u) {
        m_pendingWarnings.push_back(std::move(msg));
    }
}

std::string StatusRegistry::consumeDeferredWarning() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_pendingWarnings.empty()) return {};
    std::string out = std::move(m_pendingWarnings.front());
    m_pendingWarnings.pop_front();
    return out;
}

} // namespace bmi::core
