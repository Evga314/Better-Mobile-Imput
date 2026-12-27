#pragma once
#include <atomic>
#include <cstdint>
#include <time.h>

namespace bmi::clock {

inline int64_t nowMonotonicNs() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1'000'000'000LL + static_cast<int64_t>(ts.tv_nsec);
}

inline double nowMonotonicSec() {
    return static_cast<double>(nowMonotonicNs()) / 1e9;
}

// Configures PR_SET_TIMERSLACK(1ns) on the calling thread and returns recommended spin tail (ns).
int64_t configureThreadTimerSlack();

// High-precision hybrid wait: absolute CLOCK_MONOTONIC sleep followed by short yield spin tail.
void sleepUntilMonotonicNs(int64_t targetNs, int64_t spinMarginNs);

// Interruptible hybrid wait for background test threads. Returns false if stopFlag becomes true.
bool sleepInterruptibleUntilNs(int64_t targetNs, const std::atomic<bool>& stopFlag);

} // namespace bmi::clock
