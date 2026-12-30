#pragma once
#include <cstddef>
#include <cstdint>

namespace bmi::platform {

class AdpfSession {
public:
    static AdpfSession& get();

    // Checks symbol availability at startup so StatusRegistry shows Supported+Off instead of Unknown
    void probeOnStartup();

    // Called from GLThread each frame; automatically opens/updates/closes session based on Config
    void update(int64_t targetNs, int64_t actualWorkNs, bool uncappedFps = false);
    void closeIfOpen(const char* offReason = "Disabled by user");

private:
    AdpfSession() = default;
    void ensureApi();

    struct APerformanceHintManager;
    struct APerformanceHintSession;

    using FnGetManager    = APerformanceHintManager* (*)();
    using FnCreateSession = APerformanceHintSession* (*)(APerformanceHintManager*, const int32_t*, size_t, int64_t);
    using FnCloseSession  = void (*)(APerformanceHintSession*);
    using FnUpdateTarget  = int (*)(APerformanceHintSession*, int64_t);
    using FnReportActual  = int (*)(APerformanceHintSession*, int64_t);

    FnGetManager    m_getManager    = nullptr;
    FnCreateSession m_createSession = nullptr;
    FnCloseSession  m_closeSession  = nullptr;
    FnUpdateTarget  m_updateTarget  = nullptr;
    FnReportActual  m_reportActual  = nullptr;

    APerformanceHintSession* m_session    = nullptr;
    int32_t                  m_sessionTid = 0;
    int64_t                  m_lastTargetNs  = 0;
    int64_t                  m_lastReportNs  = 0;
    int                      m_reportErrCnt  = 0;
    int                      m_lastRtTag     = -1;
    bool                     m_apiChecked    = false;
    bool                     m_available     = false;
};

} // namespace bmi::platform
