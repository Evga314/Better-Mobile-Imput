#pragma once
#include "cbf_upstream/includes.hpp"
#include <Geode/binding/PlayLayer.hpp>
#include <atomic>
#include <deque>
#include <vector>

namespace bmi::physics {

class AndroidSimClock {
public:
    static AndroidSimClock& get();

    void reset();

    // Pause granularity verification while synthetic ms-quantized test events are being injected
    void setSyntheticInputActive(bool active) {
        m_syntheticActive.store(active, std::memory_order_release);
    }

    bool tryBuildStepQueue(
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

private:
    AndroidSimClock() = default;
    void inspectTimestampGranularity(double tsSec);

    double            m_simClock     = 0.0;
    int               m_tsSamples    = 0;
    int               m_subMsSamples = 0;
    bool              m_tsVerified   = false;
    std::atomic<bool> m_syntheticActive{false};
};

} // namespace bmi::physics
