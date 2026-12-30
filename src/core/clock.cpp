#include "clock.hpp"
#include <cerrno>
#include <sched.h>
#include <sys/prctl.h>

#ifndef PR_SET_TIMERSLACK
#define PR_SET_TIMERSLACK 29
#endif

namespace bmi::clock {

namespace {
constexpr int64_t kSpinWithLowSlackNs    = 500'000LL;   // 0.50 ms
constexpr int64_t kSpinDefaultFallbackNs = 1'000'000LL; // 1.00 ms
constexpr int64_t kInterruptibleChunkNs  = 4'000'000LL; // 4.00 ms
constexpr int64_t kInterruptibleSpinNs   = 400'000LL;   // 0.40 ms

inline void cpuYield() {
#if defined(__aarch64__)
    asm volatile("yield" ::: "memory");
#else
    sched_yield();
#endif
}
} // namespace

int64_t configureThreadTimerSlack() {
    if (prctl(PR_SET_TIMERSLACK, 1UL, 0, 0, 0) == 0) {
        return kSpinWithLowSlackNs;
    }
    return kSpinDefaultFallbackNs;
}

void sleepUntilMonotonicNs(int64_t targetNs, int64_t spinMarginNs) {
    int64_t now = nowMonotonicNs();
    if (targetNs <= now) return;

    if (spinMarginNs < 0) spinMarginNs = 0;
    int64_t sleepTarget = targetNs - spinMarginNs;
    if (sleepTarget > now) {
        timespec ts{};
        ts.tv_sec  = static_cast<time_t>(sleepTarget / 1'000'000'000LL);
        ts.tv_nsec = static_cast<long>(sleepTarget % 1'000'000'000LL);
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr) == EINTR) {
            if (nowMonotonicNs() >= sleepTarget) break;
        }
    }

    while (nowMonotonicNs() < targetNs) {
        cpuYield();
    }
}

bool sleepInterruptibleUntilNs(int64_t targetNs, const std::atomic<bool>& stopFlag) {
    while (!stopFlag.load(std::memory_order_acquire)) {
        int64_t now = nowMonotonicNs();
        if (now >= targetNs) return true;

        int64_t rem = targetNs - now;
        if (rem > kInterruptibleSpinNs) {
            int64_t stepTarget = (rem > kInterruptibleChunkNs) ? (now + kInterruptibleChunkNs) : (targetNs - kInterruptibleSpinNs);
            timespec ts{};
            ts.tv_sec  = static_cast<time_t>(stepTarget / 1'000'000'000LL);
            ts.tv_nsec = static_cast<long>(stepTarget % 1'000'000'000LL);
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr);
        } else {
            while (!stopFlag.load(std::memory_order_acquire) && nowMonotonicNs() < targetNs) {
                cpuYield();
            }
            return !stopFlag.load(std::memory_order_acquire);
        }
    }
    return false;
}

} // namespace bmi::clock
