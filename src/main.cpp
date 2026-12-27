#include "bench/report_builder.hpp"
#include "bench/sensor_probe.hpp"
#include "bench/wave_runner.hpp"
#include "core/clock.hpp"
#include "core/config.hpp"
#include "core/status.hpp"
#include "physics/cbf_adapter.hpp"
#include "platform/android/adpf_session.hpp"
#include "platform/android/egl_hooks.hpp"
#include "platform/android/touch_bridge.hpp"
#include "sync/frame_pacer.hpp"

#include <Geode/Geode.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <Geode/modify/CCDirector.hpp>
#include <Geode/ui/Notification.hpp>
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

    cfg.addListener(bmi::core::SettingGroup::Diagnostics, []() {
        if (bmi::core::Config::get().debugLog.load(std::memory_order_relaxed)) {
            log::info("\n{}", bmi::bench::buildFullReportText());
        }
    });

    bmi::platform::setPostSwapCallback([](int64_t preSwapNs, int64_t swapNs) {
        bmi::sync::FramePacer::get().onPostSwap(preSwapNs, swapNs);
    });

    log::info(
        "Better Mobile Input {} loaded (Geode {}, Stage 5 Bench & Report)\n[Config]\n{}[Status]\n{}",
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
        bmi::bench::WaveRunner::get().tick();

        bool nowInLevel = false;
        if (auto* pl = PlayLayer::get()) {
            nowInLevel = (!pl->m_isPaused && !pl->m_hasCompletedLevel);
        }
        int drifted = pacer.updatePlayLayerActivity(nowInLevel);
        if (!nowInLevel) {
            if (drifted > 0 && cfg.notifyDesync.load(std::memory_order_relaxed)) {
                auto msg = "BMI: Sync drift detected (" + std::to_string(drifted) + " frames)";
                if (auto* notif = Notification::create(msg, NotificationIcon::Warning, 3.0f)) {
                    notif->show();
                }
            }
            if (auto warn = status.consumeDeferredWarning(); !warn.empty()) {
                if (auto* notif = Notification::create(warn, NotificationIcon::Warning, 4.0f)) {
                    notif->show();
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
