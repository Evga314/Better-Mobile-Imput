#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace bmi::platform {

struct RawTouchSample {
    int64_t eventNs = 0;
    int64_t recvNs  = 0;
    int32_t action  = 0; // 0=DOWN, 1=UP, 2=MOVE, 102=HIST_MOVE
};

class TouchBridge {
public:
    static TouchBridge& get();

    // Locates Activity/GLSurfaceView, loads BmiTouchBridge DEX (API 26+), and posts UI-thread setup.
    void applyInputSettings(bool enableUnbuffered);

    // Resets retry budget on surface recreation so transient startup failures recover automatically.
    void onSurfaceChanged();

    // Non-blocking poll on GLThread to ingest async UI-thread attachment results into StatusRegistry.
    void pollAsyncStatus();

    // Updates BmiTouchBridge.dropMove only when active classic-gameplay condition changes.
    void syncMoveFilterState();

    bool isReady() const;
    bool usesNanos() const;
    int  getDroppedMoveCount() const;

    bool startTouchProbe();
    void stopTouchProbe();
    int  getTouchProbeSampleCount();
    bool fetchTouchProbeSamples(std::vector<RawTouchSample>& outSamples, int& outPackets);

    bool startLiveTapCapture();
    void stopLiveTapCapture();
    bool fetchLiveTapSamples(std::vector<RawTouchSample>& outSamples);

    // Thread-safe synthetic touch injection (normalized [0..1] coords resolved on UI thread).
    bool injectSyntheticTouch(int action, float normX = 0.72f, float normY = 0.50f, int64_t downTimeMs = 0, int64_t eventTimeMs = 0);
    bool injectSyntheticMultiTouch(int action, int pointerCount, const int* pointerIds, const float* normXs, const float* normYs, int64_t downTimeMs = 0, int64_t eventTimeMs = 0);

    // Opens the Android system Share Sheet with the given plain-text report.
    bool shareText(const std::string& title, const std::string& text);

private:
    TouchBridge() = default;
};

} // namespace bmi::platform
