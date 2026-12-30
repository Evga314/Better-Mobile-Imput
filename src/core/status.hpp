#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>

namespace bmi::core {

// Layer 1: What hardware / OS / driver supports (never downgraded by user toggles or brief pauses)
enum class Capability : uint8_t {
    Unknown = 0,
    Supported,
    Limited,
    Unsupported
};

// Layer 2: What the subsystem is doing right now under active settings & conditions
enum class RuntimeState : uint8_t {
    Off = 0,
    Active,
    Paused,
    Recovering
};

enum class SubsystemId : uint8_t {
    EglAsyncSwap = 0,
    PostSwapHook,
    DisplayMonitor,
    VsyncAnchor,
    UnbufferedTouch,
    TouchTimestamps,
    TouchBridge,
    AdpfHint,
    SpawnSyncHook,
    Count
};

inline constexpr size_t kSubsystemCount = static_cast<size_t>(SubsystemId::Count);

struct SubsystemStatus {
    Capability   capability = Capability::Unknown;
    std::string  capDetail;
    RuntimeState runtime    = RuntimeState::Off;
    std::string  runtimeDetail;
};

class StatusRegistry {
public:
    static StatusRegistry& get();

    // Detects Android API level and sets static OS-level baseline capabilities
    void probeDeviceBasics();

    void setCapability(SubsystemId id, Capability cap, std::string detail);
    void setRuntime(SubsystemId id, RuntimeState state, std::string detail);
    void setBoth(SubsystemId id, Capability cap, std::string capDetail, RuntimeState state, std::string runtimeDetail);

    SubsystemStatus getStatus(SubsystemId id) const;
    std::array<SubsystemStatus, kSubsystemCount> snapshotAll() const;

    bool isUsable(SubsystemId id) const;
    bool isFullySupported(SubsystemId id) const;

    int      apiLevel() const { return m_apiLevel.load(std::memory_order_relaxed); }
    uint64_t revision() const { return m_revision.load(std::memory_order_acquire); }

    std::string formatSummary() const;

    void        pushDeferredWarning(std::string msg);
    std::string consumeDeferredWarning();

private:
    StatusRegistry();

    mutable std::mutex m_mutex;
    std::array<SubsystemStatus, kSubsystemCount>          m_entries{};
    std::array<std::atomic<Capability>, kSubsystemCount>  m_capCache{};
    std::atomic<int>      m_apiLevel{0};
    std::atomic<uint64_t> m_revision{0};
    std::deque<std::string> m_pendingWarnings;
};

const char* subsystemName(SubsystemId id);
const char* capabilityStr(Capability cap);
const char* runtimeStateStr(RuntimeState st);

} // namespace bmi::core
