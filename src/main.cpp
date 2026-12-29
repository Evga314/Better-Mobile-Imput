#include "bench/sensor_probe.hpp"
#include "bench/wave_runner.hpp"
#include "core/clock.hpp"
#include "core/config.hpp"
#include "core/status.hpp"
#include "physics/cbf_adapter.hpp"
#include "physics/custom_tps.hpp"
#include "physics/sim_clock.hpp"
#include "platform/android/adpf_session.hpp"
#include "platform/android/egl_hooks.hpp"
#include "platform/android/touch_bridge.hpp"
#include "sync/frame_pacer.hpp"
#include "ui/i18n.hpp"
#include "ui/widgets.hpp"

#include <Geode/Geode.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <Geode/modify/CCDirector.hpp>
#include <cstdio>
#include <string>

using namespace geode::prelude;

$on_mod(Loaded) {
    auto& status = bmi::core::StatusRegistry::get();
    auto& cfg    = bmi::core::Config::get();

    status.probeDeviceBasics();
    cfg.loadAndListen();
    bmi::platform::AdpfSession::get().probeOnStartup();
    bmi::physics::cbf_adapter::init();
    bmi::physics::cbf_adapter::setFrameStartHook([](PlayLayer* pl, int64_t frameNowNs) {
        bmi::bench::WaveRunner::get().onFrameStart(pl, frameNowNs);
    });

    bmi::platform::setPostSwapCallback([](int64_t preSwapNs, int64_t swapNs) {
        bmi::sync::FramePacer::get().onPostSwap(preSwapNs, swapNs);
    });

    log::info(
        "Better Mobile Input {} loaded (Geode {}, Stage 6 UI & Full Release)\n[Config]\n{}[Status]\n{}",
        Mod::get()->getVersion().toVString(),
        Loader::get()->getVersion().toVString(),
        cfg.formatSummary(),
        status.formatSummary()
    );
}

class $modify(BmiDirector, CCDirector) {
    void drawScene() {
        static EGLSurface s_lastSurface  = EGL_NO_SURFACE;
        static int        s_lastInterval = -1;

        EGLDisplay dpy  = EGL_NO_DISPLAY;
        EGLSurface surf = EGL_NO_SURFACE;

        auto& cfg    = bmi::core::Config::get();
        auto& status = bmi::core::StatusRegistry::get();
        auto& egl    = bmi::platform::getEglApi();
        auto& bridge = bmi::platform::TouchBridge::get();
        auto& pacer  = bmi::sync::FramePacer::get();

        if (egl.getDisplay && egl.getSurface && egl.swapInterval) {
            dpy  = egl.getDisplay();
            surf = egl.getSurface(EGL_DRAW);
            if (surf != EGL_NO_SURFACE) {
                bmi::platform::setMainSurface(surf);
            }

            int desiredInterval = cfg.disableVsync.load(std::memory_order_relaxed) ? 0 : 1;
            if (dpy != EGL_NO_DISPLAY && surf != EGL_NO_SURFACE &&
                (surf != s_lastSurface || desiredInterval != s_lastInterval)) {
                bool surfaceChanged = (surf != s_lastSurface);
                s_lastSurface  = surf;
                s_lastInterval = desiredInterval;

                EGLBoolean ok = egl.swapInterval(dpy, desiredInterval);
                if (ok == EGL_TRUE) {
                    status.setBoth(
                        bmi::core::SubsystemId::EglAsyncSwap,
                        bmi::core::Capability::Supported, "eglSwapInterval supported",
                        desiredInterval == 0 ? bmi::core::RuntimeState::Active : bmi::core::RuntimeState::Off,
                        desiredInterval == 0 ? "eglSwapInterval(0) async active" : "eglSwapInterval(1) system VSync"
                    );
                } else {
                    EGLint err = egl.getError ? egl.getError() : 0;
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "eglSwapInterval(%d) failed (0x%x)", desiredInterval, err);
                    status.setBoth(
                        bmi::core::SubsystemId::EglAsyncSwap,
                        bmi::core::Capability::Unsupported, buf,
                        bmi::core::RuntimeState::Off, "SwapInterval control unavailable"
                    );
                }

                if (surfaceChanged) {
                    pacer.onSurfaceChanged();
                    bridge.onSurfaceChanged();
                    cfg.inputApplyPending.store(true, std::memory_order_release);
                }
            }

            if (dpy != EGL_NO_DISPLAY && surf != EGL_NO_SURFACE) {
                bmi::platform::tryInstallPostSwapHook();
            }
        }

        if (cfg.inputApplyPending.exchange(false, std::memory_order_acq_rel)) {
            bridge.applyInputSettings(cfg.unbufferedInput.load(std::memory_order_relaxed));
        }

        bridge.pollAsyncStatus();
        bridge.syncMoveFilterState();
        bmi::bench::SensorProbe::get().tick();

        bool nowInLevel = false;
        if (auto* pl = PlayLayer::get()) {
            nowInLevel = (!pl->m_isPaused && !pl->m_hasCompletedLevel);
        }
        int drifted = pacer.updatePlayLayerActivity(nowInLevel);
        if (!nowInLevel) {
            if (drifted > 0 && cfg.notifyDesync.load(std::memory_order_relaxed)) {
                char msgBuf[128];
                std::snprintf(msgBuf, sizeof(msgBuf), bmi::ui::tr(bmi::ui::StrKey::NotifSyncDriftFmt), drifted);
                bmi::ui::showBmiToast(msgBuf, NotificationIcon::Warning, 3.0f);
            }
            if (auto warn = status.consumeDeferredWarning(); !warn.empty()) {
                bmi::ui::showBmiToast(warn, NotificationIcon::Warning, 4.0f);
            }
            if (cfg.notifyDesync.load(std::memory_order_relaxed)) {
                double manTps = 0.0, detTps = 240.0;
                if (bmi::physics::CustomTpsTracker::get().consumeMismatchWarning(manTps, detTps)) {
                    // Clear any resync warnings caused by the same manual TPS mismatch
                    (void)bmi::physics::AndroidSimClock::get().consumeResyncWarning();
                    char msgBuf[160];
                    std::snprintf(
                        msgBuf, sizeof(msgBuf),
                        bmi::ui::tr(bmi::ui::StrKey::NotifTpsMismatchFmt),
                        manTps, detTps
                    );
                    bmi::ui::showBmiToast(msgBuf, NotificationIcon::Warning, 4.5f);
                } else if (int resyncs = bmi::physics::AndroidSimClock::get().consumeResyncWarning(); resyncs > 0) {
                    char msgBuf[160];
                    std::snprintf(
                        msgBuf, sizeof(msgBuf),
                        bmi::ui::tr(bmi::ui::StrKey::NotifSimResyncFmt),
                        resyncs
                    );
                    bmi::ui::showBmiToast(msgBuf, NotificationIcon::Warning, 4.0f);
                }
            }
        }

        pacer.beforeDrawScene();
        int64_t tDrawStart = bmi::clock::nowMonotonicNs();
        CCDirector::drawScene();
        int64_t drawNs = bmi::clock::nowMonotonicNs() - tDrawStart;
        pacer.afterDrawScene(drawNs, dpy, surf);
    }
};
